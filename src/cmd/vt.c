#include <u.h>
#include <libc.h>
#include <fcall.h>
#include <9pclient.h>
#include <thread.h>
#include "acme/vtlaunch.h"

void
threadmain(int argc, char **argv)
{
	CFsys *fs;
	CFid *fid;
	char request[VtLaunchMax];
	size_t len, n;
	int i;
	long written;

	argv0 = argv[0];
	argv++;
	argc--;
	if(argc > 0 && strcmp(argv[0], "--") == 0){
		argv++;
		argc--;
	}
	if(argc > 0 && argv[0][0] == '\0')
		sysfatal("empty command name");
	if(getwd(request, sizeof request) == nil)
		sysfatal("getwd: %r");
	len = strlen(request) + 1;
	for(i=0; i<argc; i++){
		n = strlen(argv[i]) + 1;
		if(n > sizeof request - len)
			sysfatal("working directory and arguments exceed %d bytes", VtLaunchMax);
		memmove(request+len, argv[i], n);
		len += n;
	}

	fs = nsmount("acme", "");
	if(fs == nil)
		sysfatal("mount acme: %r");
	fid = fsopen(fs, VtLaunchFile, OWRITE);
	if(fid == nil)
		sysfatal("open acme/%s: %r", VtLaunchFile);
	written = fspwrite(fid, request, len, 0);
	if(written < 0)
		sysfatal("launch: %r");
	if(written != len)
		sysfatal("short write to acme/%s", VtLaunchFile);
	fsclose(fid);
	fsunmount(fs);
	threadexitsall(nil);
}
