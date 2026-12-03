#!/bin/sh

pathregexp()
{
	printf '%s\n' "$1" | command -p sed 's/[][$()*+.?^\\|;]/\\&/g'
}

case $# in
0)
	old=/usr/local/plan9
	# A previously installed tree may have a different hard-coded root.
	previous=$(command -p sed -n '1s;^#!\(/.*\)/bin/rc$;\1;p' "$PLAN9/bin/9.rc")
	if [ -n "$previous" ] && [ "$previous" != "$old" ]; then
		old="$old|$(pathregexp "$previous")"
	fi
	;;
1)
	old=$(pathregexp "$(cleanname "$1")")
	;;
*)
	echo 'usage: moveplan9.sh [oldpath]' 1>&2
	exit 1
esac

new=$(cleanname "$PLAN9_TARGET")

if [ X"$new" = X"" ]
then
	echo cleanname failed 1>&2
	exit 2
fi

new=$(printf '%s\n' "$new" | command -p sed 's/[&;\\]/\\&/g')
cd "$PLAN9" || exit 1
sam -d $(cat lib/moveplan9.files) >/dev/null 2>&1 <<EOF
X ,s;($old)(\$|/|});$new\\2;g
X/'/w
q
EOF

