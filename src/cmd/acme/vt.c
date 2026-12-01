#include <u.h>
#include <libc.h>
#include <draw.h>
#include <thread.h>
#include <cursor.h>
#include <mouse.h>
#include <keyboard.h>
#include <frame.h>
#include <fcall.h>
#include <plumb.h>
#include <libsec.h>
#include "dat.h"
#include "fns.h"
#include "vtlaunch.h"

#ifdef __linux__
#include "vtpty.h"
#include "vtrender.h"

enum {
	VtChunk = 4096,
	VtMaxSize = 512,
	VtPasteMax = 32*1024,
	VtStack = 65536,
};

struct Vt
{
	Window *w;
	Vtpty *pty;
	Vtrender *term;
	Channel *output;
	int rows;
	int cols;
	int cellwidth;
	int writefailed;
};

typedef struct Vtoutput Vtoutput;
struct Vtoutput
{
	int n;
	char data[VtChunk];
};

typedef struct Vtstart Vtstart;
struct Vtstart
{
	Vtlaunch *launch;
	Channel *ready;
	Channel *output;
	Vtpty *pty;
	int rows;
	int cols;
	char err[ERRMAX];
};

static void
vtfree(Vt *v)
{
	vtrenderfree(v->term);
	free(v);
}

void
vtclose(Window *w)
{
	Vt *v;

	v = w->vt;
	if(v == nil)
		return;
	w->vt = nil;
	v->w = nil;
	if(v->pty != nil)
		vtptyhangup(v->pty);
	if(v->output == nil)
		vtfree(v);
}

static int
vtvisible(Window *w)
{
	return w->col != nil && (w->col->safe || w->col->w[0] == w)
		&& w->body.fr.maxlines > 0 && Dx(w->body.fr.r) > 0;
}

static void
vtdraw(Vt *v)
{
	Window *w;

	w = v->w;
	if(w != nil && vtvisible(w))
		vtrenderdraw(v->term, w->body.fr.r, w->body.fr.font, v->cellwidth);
}

void
vtresize(Window *w)
{
	Vt *v;
	Rectangle r;
	int rows, cols;

	v = w->vt;
	r = w->body.fr.r;
	if(Dy(r) == 0 || Dx(r) <= 0)
		return;
	v->cellwidth = max(1, stringwidth(w->body.fr.font, "0"));
	rows = min(VtMaxSize, max(1, Dy(r)/w->body.fr.font->height));
	cols = min(VtMaxSize, max(1, Dx(r)/v->cellwidth));
	if(rows != v->rows || cols != v->cols){
		v->rows = rows;
		v->cols = cols;
		vtrendersize(v->term, rows, cols);
		if(v->pty != nil)
			vtptysize(v->pty, rows, cols);
	}
	vtrenderinvalidate(v->term);
	/* winresize also runs while a previously hidden column is being laid out. */
	vtrenderdraw(v->term, r, w->body.fr.font, v->cellwidth);
}

static void
vtwrite(const char *data, size_t n, void *arg)
{
	Vt *v;

	v = arg;
	if(v->pty != nil && vtptywrite(v->pty, data, n) < 0)
		v->writefailed = TRUE;
}

void
vtkey(Window *w, Rune r)
{
	Vt *v;

	v = w->vt;
	if(v->pty != nil)
		vtrenderkey(v->term, r);
}

void
vtpaste(Window *w)
{
	char *s;
	Rune *r;
	Vt *v;
	int n;

	v = w->vt;
	if(v->pty == nil)
		return;
	acmegetsnarf();
	if(snarfbuf.nc == 0)
		return;
	if(snarfbuf.nc > VtPasteMax){
		warning(nil, "vt: snarf buffer exceeds %d bytes\n", VtPasteMax);
		return;
	}
	r = runemalloc(snarfbuf.nc);
	bufread(&snarfbuf, 0, r, snarfbuf.nc);
	s = runetobyte(r, snarfbuf.nc);
	free(r);
	n = strlen(s);
	if(n > VtPasteMax)
		warning(nil, "vt: snarf buffer exceeds %d bytes\n", VtPasteMax);
	else{
		v->writefailed = FALSE;
		vtrenderpaste(v->term, s, n);
		if(v->writefailed)
			warning(nil, "vt: terminal input queue full or closed\n");
	}
	free(s);
}

/* Only this worker performs blocking PTY operations. */
static void
vtreadproc(void *arg)
{
	Vtstart *s;
	Channel *output;
	Vtoutput msg;
	Vtpty *pty;

	s = arg;
	output = s->output;
	pty = vtptyopen(s->launch, s->rows, s->cols);
	s->pty = pty;
	if(pty == nil)
		rerrstr(s->err, sizeof s->err);
	sendul(s->ready, 1);
	if(pty != nil){
		memset(&msg, 0, sizeof msg);
		do{
			msg.n = vtptyread(pty, msg.data, sizeof msg.data);
			send(output, &msg);
		}while(msg.n > 0);
	}
	threadexits(nil);
}

static void
vtupdatethread(void *arg)
{
	Vt *v;
	Vtoutput msg;
	Window *w;

	v = arg;
	for(;;){
		recv(v->output, &msg);
		qlock(&row.lk);
		w = v->w;
		if(msg.n <= 0){
			vtptyfree(v->pty);
			v->pty = nil;
			chanfree(v->output);
			v->output = nil;
			if(w == nil)
				vtfree(v);
			else{
				vtrenderdone(v->term);
				vtdraw(v);
				flushimage(display, 1);
			}
			qunlock(&row.lk);
			threadexits(nil);
		}
		if(w != nil){
			vtrenderfeed(v->term, msg.data, msg.n);
			vtdraw(v);
			flushimage(display, 1);
		}
		qunlock(&row.lk);
	}
}

int
vtlaunch(char *data, uint n)
{
	char *p, *end, *a, **argv;
	Window *w;
	Vt *v;
	Vtstart s;
	Reffont *rf;
	Rune name[32];
	int argc, i;

	if(n < 2 || n > VtLaunchMax || data[0] != '/' || data[n-1] != 0){
		werrstr("invalid vt launch request");
		return -1;
	}
	end = data+n;
	p = data+strlen(data)+1;
	if(p < end && *p == 0){
		werrstr("empty vt command");
		return -1;
	}
	argc = 0;
	for(a=p; a<end; a+=strlen(a)+1)
		argc++;
	argv = emalloc((argc+1)*sizeof argv[0]);
	for(i=0; i<argc; i++){
		argv[i] = p;
		p += strlen(p)+1;
	}
	argv[argc] = nil;
	v = emalloc(sizeof *v);
	v->term = vtrendernew(vtwrite, v);
	if(v->term == nil){
		free(argv);
		free(v);
		werrstr("vt: cannot allocate terminal screen");
		return -1;
	}
	s.launch = vtptyprepare(data, argv);
	free(argv);
	if(s.launch == nil){
		vtfree(v);
		return -1;
	}

	v->output = chancreate(sizeof(Vtoutput), 0);
	v->rows = 24;
	v->cols = 80;
	vtrendersize(v->term, v->rows, v->cols);
	qlock(&row.lk);
	w = makenewwindow(nil);
	v->w = w;
	w->vt = v;
	w->filemenu = FALSE;
	rf = rfget(TRUE, FALSE, FALSE, nil);
	if(rf != nil){
		rfclose(w->body.reffont);
		w->body.reffont = rf;
		w->body.fr.font = rf->f;
	}
	runesnprint(name, nelem(name), "+vt-%d", w->id);
	winsetname(w, name, runestrlen(name));
	winresize(w, w->r, FALSE, TRUE);
	s.rows = v->rows;
	s.cols = v->cols;
	s.output = v->output;
	s.ready = chancreate(sizeof(ulong), 0);
	qunlock(&row.lk);

	proccreate(vtreadproc, &s, VtStack);
	recvul(s.ready);
	chanfree(s.ready);

	qlock(&row.lk);
	w = v->w;
	if(s.pty == nil){
		chanfree(v->output);
		v->output = nil;
		if(w != nil){
			winlock(w, 'F');
			colclose(w->col, w, TRUE);
			winunlock(w);
		}else
			vtfree(v);
		qunlock(&row.lk);
		werrstr("%s", s.err);
		return -1;
	}
	v->pty = s.pty;
	if(w == nil)
		vtptyhangup(v->pty);
	else{
		vtptysize(v->pty, v->rows, v->cols);
		xfidlog(w, "new");
	}
	threadcreate(vtupdatethread, v, VtStack);
	qunlock(&row.lk);
	if(w == nil){
		werrstr("vt window closed during launch");
		return -1;
	}
	return 0;
}

#else

int
vtlaunch(char *data, uint n)
{
	USED(data);
	USED(n);
	werrstr("vt is unavailable on this host");
	return -1;
}

void
vtclose(Window *w)
{
	USED(w);
}

void
vtresize(Window *w)
{
	USED(w);
}

void
vtkey(Window *w, Rune r)
{
	USED(w);
	USED(r);
}

void
vtpaste(Window *w)
{
	USED(w);
}

#endif
