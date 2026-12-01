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
#include "vtrender.h"
#include "libvterm/include/vterm.h"

enum {
	Ncolors = 128,
	PasteExtra = 32,
};

typedef struct Vtcolor Vtcolor;
struct Vtcolor
{
	uint	rgba;
	Image	*image;
};

struct Vtrender
{
	VTerm	*term;
	VTermScreen *grid;
	int	rows;
	int	cols;
	int	dirty0;
	int	dirty1;
	int	repaint;
	VTermPos cursor;
	int	cursorvisible;
	int	done;
	Rectangle lastrect;
	Font	*lastfont;
	int	lastwidth;
	Vtcolor	colors[Ncolors];
	void	(*output)(const char *, size_t, void *);
	void	*arg;
	char	*paste;
	size_t	npaste;
	size_t	pastecap;
};

static void
dirty(Vtrender *v, int first, int end)
{
	if(first < v->dirty0)
		v->dirty0 = first;
	if(end > v->dirty1)
		v->dirty1 = end;
}

static int
damage(VTermRect r, void *arg)
{
	dirty(arg, r.start_row, r.end_row);
	return 1;
}

static int
movecursor(VTermPos p, VTermPos old, int visible, void *arg)
{
	Vtrender *v;

	v = arg;
	dirty(v, old.row, old.row+1);
	dirty(v, p.row, p.row+1);
	v->cursor = p;
	v->cursorvisible = visible;
	return 1;
}

static int
settermprop(VTermProp prop, VTermValue *val, void *arg)
{
	Vtrender *v;

	v = arg;
	if(prop == VTERM_PROP_CURSORVISIBLE){
		v->cursorvisible = val->boolean;
		dirty(v, v->cursor.row, v->cursor.row+1);
	}
	/* The screen handles ALTSCREEN and reverse video internally. */
	return 1;
}

static const VTermScreenCallbacks callbacks = {
	.damage = damage,
	.movecursor = movecursor,
	.settermprop = settermprop,
};

static void
output(const char *s, size_t n, void *arg)
{
	Vtrender *v;

	v = arg;
	if(v->paste == nil)
		v->output(s, n, v->arg);
	else if(n <= v->pastecap - v->npaste){
		memmove(v->paste + v->npaste, s, n);
		v->npaste += n;
	}
}

Vtrender*
vtrendernew(void (*writefn)(const char *, size_t, void *), void *arg)
{
	Vtrender *v;

	v = mallocz(sizeof *v, 1);
	if(v == nil)
		return nil;
	v->rows = 1;
	v->cols = 1;
	v->term = vterm_new(v->rows, v->cols);
	if(v->term == nil){
		free(v);
		return nil;
	}
	v->output = writefn;
	v->arg = arg;
	vterm_set_utf8(v->term, 1);
	vterm_output_set_callback(v->term, output, v);
	v->grid = vterm_obtain_screen(v->term);
	vterm_screen_set_callbacks(v->grid, &callbacks, v);
	vterm_screen_set_damage_merge(v->grid, VTERM_DAMAGE_SCREEN);
	vterm_screen_enable_altscreen(v->grid, 1);
	vterm_screen_reset(v->grid, 1);
	vtrenderinvalidate(v);
	return v;
}

void
vtrenderfree(Vtrender *v)
{
	int i;

	for(i=0; i<Ncolors; i++)
		freeimage(v->colors[i].image);
	vterm_free(v->term);
	free(v);
}

void
vtrendersize(Vtrender *v, int rows, int cols)
{
	if(v->rows == rows && v->cols == cols)
		return;
	v->rows = rows;
	v->cols = cols;
	vterm_set_size(v->term, rows, cols);
	vtrenderinvalidate(v);
}

void
vtrenderinvalidate(Vtrender *v)
{
	v->repaint = 1;
}

void
vtrenderdone(Vtrender *v)
{
	v->done = 1;
	dirty(v, v->cursor.row, v->cursor.row+1);
}

static Image*
colorimage(Vtrender *v, VTermColor c, int isbg)
{
	uint rgba, hash;
	Vtcolor *slot;
	Image *image;

	if(VTERM_COLOR_IS_DEFAULT_FG(&c))
		return textcols[TEXT];
	if(VTERM_COLOR_IS_DEFAULT_BG(&c))
		return textcols[BACK];
	vterm_screen_convert_color_to_rgb(v->grid, &c);
	rgba = ((uint)c.rgb.red<<24) | ((uint)c.rgb.green<<16) | ((uint)c.rgb.blue<<8) | 0xFF;
	hash = (c.rgb.red*31u + c.rgb.green*17u + c.rgb.blue) % Ncolors;
	slot = &v->colors[hash];
	if(slot->image != nil && slot->rgba == rgba)
		return slot->image;
	image = allocimage(display, Rect(0,0,1,1), RGB24, 1, rgba);
	if(image == nil)
		return textcols[isbg ? BACK : TEXT];
	freeimage(slot->image);
	slot->image = image;
	slot->rgba = rgba;
	return image;
}

static void
drawrow(Vtrender *v, Rectangle r, int row, Font *f, int width)
{
	Rectangle cellr, clip;
	VTermPos p;
	VTermScreenCell cell;
	Image *bg, *fg;
	Rune rs[VTERM_MAX_CHARS_PER_CELL];
	int i, reverse, y;

	draw(screen, r, textcols[BACK], nil, ZP);
	p.row = row;
	for(p.col=0; p.col<v->cols; p.col++){
		vterm_screen_get_cell(v->grid, p, &cell);
		if(cell.chars[0] == (uint32_t)-1)
			continue;
		cellr = r;
		cellr.min.x += p.col*width;
		cellr.max.x = cellr.min.x+cell.width*width;
		if(cellr.max.x > r.max.x)
			cellr.max.x = r.max.x;
		if(Dx(cellr) <= 0)
			break;
		reverse = cell.attrs.reverse;
		if(!v->done && v->cursorvisible && row == v->cursor.row &&
		    v->cursor.col >= p.col && v->cursor.col < p.col+cell.width)
			reverse = !reverse;
		bg = colorimage(v, reverse ? cell.fg : cell.bg, 1);
		if(bg != textcols[BACK])
			draw(screen, cellr, bg, nil, ZP);
		if(cell.attrs.conceal)
			continue;
		if(cell.chars[0] == 0 && !cell.attrs.underline && !cell.attrs.strike)
			continue;
		fg = colorimage(v, reverse ? cell.bg : cell.fg, 0);
		for(i=0; i<nelem(rs) && cell.chars[i]!=0; i++)
			rs[i] = cell.chars[i];
		clip = cellr;
		if(i > 0 && cell.chars[0] != ' ' && rectclip(&clip, screen->clipr)){
			_string(screen, cellr.min, fg, ZP, f, nil, rs, 1, clip, nil, ZP, SoverD);
			if(cell.attrs.bold)
				_string(screen, addpt(cellr.min, Pt(1, 0)), fg, ZP, f, nil, rs, 1,
					clip, nil, ZP, SoverD);
			if(i > 1)
				_string(screen, cellr.min, fg, ZP, f, nil, rs+1, i-1, clip, nil, ZP, SoverD);
		}
		if(cell.attrs.underline){
			y = cellr.max.y-1;
			draw(screen, Rect(cellr.min.x, y, cellr.max.x, y+1), fg, nil, ZP);
			if(cell.attrs.underline == VTERM_UNDERLINE_DOUBLE && y-cellr.min.y > 1)
				draw(screen, Rect(cellr.min.x, y-2, cellr.max.x, y-1), fg, nil, ZP);
		}
		if(cell.attrs.strike){
			y = (cellr.min.y+cellr.max.y)/2;
			draw(screen, Rect(cellr.min.x, y, cellr.max.x, y+1), fg, nil, ZP);
		}
	}
}

void
vtrenderdraw(Vtrender *v, Rectangle r, Font *f, int width)
{
	int row, first, end;
	Rectangle line;

	if(Dx(r) < width || Dy(r) < f->height)
		return;
	vterm_screen_flush_damage(v->grid);
	if(v->repaint || !eqrect(r, v->lastrect) || f != v->lastfont || width != v->lastwidth){
		draw(screen, r, textcols[BACK], nil, ZP);
		v->lastrect = r;
		v->lastfont = f;
		v->lastwidth = width;
		v->repaint = 0;
		dirty(v, 0, v->rows);
	}
	first = v->dirty0 < 0 ? 0 : v->dirty0;
	end = min(v->rows, v->dirty1);
	v->dirty0 = v->rows;
	v->dirty1 = 0;
	for(row=first; row<end; row++){
		line = r;
		line.min.y += row*f->height;
		line.max.y = line.min.y+f->height;
		if(line.max.y > r.max.y)
			line.max.y = r.max.y;
		if(Dy(line) > 0)
			drawrow(v, line, row, f, width);
	}
}

void
vtrenderfeed(Vtrender *v, const char *s, int n)
{
	vterm_input_write(v->term, s, n);
}

void
vtrenderkey(Vtrender *v, Rune r)
{
	VTermKey key;

	switch(r){
	case '\r':
	case '\n': key = VTERM_KEY_ENTER; break;
	case '\t': key = VTERM_KEY_TAB; break;
	case Kbs: key = VTERM_KEY_BACKSPACE; break;
	case Kesc: key = VTERM_KEY_ESCAPE; break;
	case Kup: key = VTERM_KEY_UP; break;
	case Kdown: key = VTERM_KEY_DOWN; break;
	case Kleft: key = VTERM_KEY_LEFT; break;
	case Kright: key = VTERM_KEY_RIGHT; break;
	case Kins: key = VTERM_KEY_INS; break;
	case Kdel: key = VTERM_KEY_DEL; break;
	case Khome: key = VTERM_KEY_HOME; break;
	case Kend: key = VTERM_KEY_END; break;
	case Kpgup: key = VTERM_KEY_PAGEUP; break;
	case Kpgdown: key = VTERM_KEY_PAGEDOWN; break;
	default:
		if(r >= KF+1 && r <= KF+12)
			key = VTERM_KEY_FUNCTION(r-KF);
		else{
			vterm_keyboard_unichar(v->term, r, VTERM_MOD_NONE);
			return;
		}
	}
	vterm_keyboard_key(v->term, key, VTERM_MOD_NONE);
}

void
vtrenderpaste(Vtrender *v, const char *s, int n)
{
	char *buf;

	if(n <= 0)
		return;
	v->pastecap = (size_t)n + PasteExtra;
	buf = malloc(v->pastecap);
	if(buf == nil)
		return;
	v->paste = buf;
	v->npaste = 0;
	vterm_keyboard_start_paste(v->term);
	output(s, n, v);
	vterm_keyboard_end_paste(v->term);
	v->paste = nil;
	v->output(buf, v->npaste, v->arg);
	free(buf);
}
