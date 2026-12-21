# Shared parts of the upscale-next device jobs (sourced by pi-*.sh and iris-*.sh).

# The live KDE Wayland session of this user, found at run time: exports WAYLAND_DISPLAY,
# XDG_RUNTIME_DIR (and DBUS_SESSION_BUS_ADDRESS, DISPLAY, XAUTHORITY where known). kwin_wayland
# and plasmashell must run. Where the values come from, first found: the session's own
# session.env (Command OS writes /run/command-kde/session.env on the Pi), plasmashell's environment
# (not readable on the Pi), kwin_wayland's --socket in /run/command-kde or /run/user/UID, or the
# only wayland-N socket there. Returns 1 with KDE_WHY set if there is no live KDE.
kde_env() {
	KDE_WHY=
	local uid kw ps v e d sock from=
	uid=$(id -u)
	kw=$(pgrep -u "$uid" -x kwin_wayland | head -1)
	ps=$(pgrep -u "$uid" -x plasmashell | head -1)
	if [ -z "$kw" ] || [ -z "$ps" ]; then
		KDE_WHY="kwin_wayland=${kw:-none} plasmashell=${ps:-none}"
		pgrep -x Hyprland >/dev/null && KDE_WHY="$KDE_WHY (Hyprland is running, not KDE)"
		return 1
	fi
	unset WAYLAND_DISPLAY
	for d in /run/command-kde /run/user/$uid; do
		if [ -r "$d/session.env" ] && grep -q '^WAYLAND_DISPLAY=' "$d/session.env"; then
			for v in WAYLAND_DISPLAY XDG_RUNTIME_DIR DBUS_SESSION_BUS_ADDRESS DISPLAY XAUTHORITY; do
				e=$(grep -m1 "^$v=" "$d/session.env" | cut -d= -f2-); [ -n "$e" ] && export "$v=$e"
			done
			from=$d/session.env; break
		fi
	done
	if [ -z "$from" ] && [ -r /proc/$ps/environ ] && tr '\0' '\n' < /proc/$ps/environ | grep -q '^WAYLAND_DISPLAY='; then
		for v in WAYLAND_DISPLAY XDG_RUNTIME_DIR DBUS_SESSION_BUS_ADDRESS DISPLAY XAUTHORITY; do
			e=$(tr '\0' '\n' < /proc/$ps/environ | grep -m1 "^$v=" | cut -d= -f2-); [ -n "$e" ] && export "$v=$e"
		done
		from="plasmashell environ"
	fi
	if [ -z "$from" ]; then
		e=$(tr '\0' ' ' < /proc/$kw/cmdline | sed -nE 's/.*--socket[= ]([^ ]+).*/\1/p')
		for d in /run/command-kde /run/user/$uid; do
			if [ -n "$e" ] && [ -S "$d/$e" ]; then export XDG_RUNTIME_DIR=$d WAYLAND_DISPLAY=$e; from="kwin --socket"; break; fi
			sock=$(ls "$d"/wayland-[0-9] 2>/dev/null)
			if [ -z "$e" ] && [ "$(echo "$sock" | grep -c .)" = 1 ]; then export XDG_RUNTIME_DIR=$d WAYLAND_DISPLAY=$(basename "$sock"); from="only socket"; break; fi
		done
	fi
	[ -n "$from" ] && [ -n "${WAYLAND_DISPLAY:-}" ] || { KDE_WHY="kwin_wayland $kw runs but its Wayland socket was not found"; return 1; }
	sock=$WAYLAND_DISPLAY; [ "${sock#/}" = "$sock" ] && sock=$XDG_RUNTIME_DIR/$sock
	[ -S "$sock" ] || { KDE_WHY="no socket $sock (from $from)"; return 1; }
	export QT_QPA_PLATFORM=wayland XDG_SESSION_TYPE=wayland
	KDE_WHY="kwin_wayland=$kw plasmashell=$ps WAYLAND_DISPLAY=$WAYLAND_DISPLAY XDG_RUNTIME_DIR=$XDG_RUNTIME_DIR from=$from"
}

# The graph's impl name of an upchain chain.
impl_of() {
	case $1 in
	sep_bilinear_f) echo bilinear ;; sep_catmull_f) echo catmull ;; sep_edge_f) echo edge ;;
	sep_nis_f) echo nis ;; sep_nis_gather_f) echo nis_gather ;;
	sep_bilinear_c) echo bilinear_compute ;; sep_catmull_c) echo catmull_compute ;; sep_edge_c) echo edge_compute ;;
	sep_nis_px_c) echo nis_px_compute ;; sep_nis_cs) echo nis_compute ;; sep_nis_cs16) echo nis_compute16 ;;
	sep_nis_cs_half) echo nis_compute_half ;; *) echo "${1#sep_}" ;;
	esac
}

# The spec for one chain: next.spec.in with the NIS constants; slow chains (NIS) time fewer
# repetitions (5 of 5 chains, 2 warm) so a slow device stays inside the job's time.
spec_for() { # chain out.spec
	local p; p=$(sed 's/^push=//' nis_push.txt)
	local slow=0; case $1 in *nis*) slow=1 ;; esac
	sed "s|@NIS_PUSH@|$p|" next.spec.in | awk -v slow=$slow '
		slow && /^reps / { print "reps 5"; next }
		slow && /^warm_ms / { print; print "per 5"; print "warm 2"; next }
		{ print }' > "$2"
}

# "sample upscale IMPL gpu=MS noise=MS ..." from upchain output: the upscale pass (PASS 1) alone.
samples_of() { # log machine driver
	local chain impl tot mn mx ms lo hi
	grep '^CHAIN' "$1" | while read -r _ chain tot mn mx _; do
		impl=$(impl_of "$chain")
		ms=$(grep "^PASS $chain 1 " "$1" | sed -E 's/.* ms=([0-9.]+).*/\1/')
		lo=${mn#min_ms=}; hi=${mx#max_ms=}
		[ -n "$ms" ] && echo "sample upscale $impl gpu=$ms noise=$(awk -v a="$lo" -v b="$hi" 'BEGIN{printf "%.4f", (b-a)/2}') machine=$2 driver=$3 chain=$chain ${tot}"
	done
}

# A visible terminal on the KDE screen running a command (konsole, else foot); in the background,
# its pid in TERM_PID. Returns 1 if there is neither.
show_term() { # title command...
	local title=$1; shift
	if command -v konsole >/dev/null; then konsole --separate --hide-menubar -p tabtitle="$title" -e "$@" &
	elif command -v foot >/dev/null; then foot --title "$title" "$@" &
	else return 1; fi
	TERM_PID=$!
}

# The checkerboard reconstruction prototype (checkerboard/vk_resolve.cpp): columns pattern, both
# history filters, against its own 720p -> 1080p bilinear pass. Built by cb_build; cb_run prints
# the raw lines and "sample checkerboard <impl> gpu=<ms> ..." (impls columns_bilinear,
# columns_catmull, bilinear). N passes per timestamp pair, 5 timed repeats.
cb_build() { # -> bin/vk_resolve (needs C++20); 1 if it does not build
	local binary=bin/vk_resolve
	[[ $binary -nt checkerboard/vk_resolve.cpp && $binary -nt checkerboard/resolve_gpu.h &&
	   $binary -nt checkerboard/resolve_ref.h && $binary -nt checkerboard/scene.h ]] && return 0
	${CXX:-c++} -std=c++20 -O2 -pthread -o bin/vk_resolve checkerboard/vk_resolve.cpp -ldl 2> bin/vk_resolve.build.log ||
		${CXX:-c++} -std=c++20 -O2 -pthread -o bin/vk_resolve checkerboard/vk_resolve.cpp 2>> bin/vk_resolve.build.log
}
cb_samples() { # log machine driver
	sed -nE 's/^time columns (resolve, bilinear history|resolve, Catmull-Rom history|720p bilinear upscale), 1920x1080 rgba16f: ([0-9.]+) ms per pass \(median of ([0-9]+) x ([0-9]+), range ([0-9.]+)-([0-9.]+)\).*/\1|\2|\3|\4|\5|\6/p' "$1" |
	while IFS='|' read -r what ms reps n lo hi; do
		case $what in *bilinear\ history) impl=columns_bilinear ;; *Catmull*) impl=columns_catmull ;; *) impl=bilinear ;; esac
		awk -v i=$impl -v g=$ms -v lo=$lo -v hi=$hi -v m=$2 -v d=$3 -v r=$reps -v n=$n \
			'BEGIN{printf "sample checkerboard %s gpu=%s noise=%.4f machine=%s driver=%s passes=%sx%s source=vk_resolve\n", i, g, (hi-lo)/2, m, d, r, n}'
	done
}
