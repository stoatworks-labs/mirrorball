#!/usr/bin/env bash
#
# Everything, in the order that fails fastest.
#
# The build is universal on purpose. An arm64-only bundle builds and tests
# perfectly well here and then fails to load in an Intel Resolume, and the
# build log calls it a success either way -- so the architecture is checked
# with lipo, never with the log.
#
#     OXBOW=/path/to/oxbow tools/verify.sh [BUILD_DIR]
#
# Without oxbow this FAILS: what a host reads off the bundle (the id, the
# 16-byte name, the type) and a render through a real host's calls are
# checked by nothing else.
#
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${1:-$REPO/build-verify}"

cd "$REPO"

step() { printf '\n\033[1m== %s\033[0m\n' "$1"; }
fail() { printf '\033[31mFAIL\033[0m %s\n' "$1"; exit 1; }

#---------------------------------------------------------------------------
# GLSL reserved words, declared as identifiers.
#
# glslc catches these, but glslc is optional -- so the trap most likely to be
# walked into gets its own grep that always runs. The list is GLSL 4.10's
# keywords reserved for future use (3.6) plus the ones already bitten in the
# fleet: `packed` passed Apple's compiler and glslc and failed only Mesa;
# noise1..noise4 are built-ins a user function is silently shadowed by.
#---------------------------------------------------------------------------
reserved_words() {
	local words="common partition active asm class union enum typedef template this resource goto inline noinline
	             public static extern external interface long short half fixed unsigned superp input output filter
	             sizeof cast namespace using packed sample patch layout flat smooth noperspective precise
	             noise1 noise2 noise3 noise4"
	local bad=0 word
	for word in $words; do
		if command grep -nE "(float|int|uint|bool|vec[234]|ivec[234]|uvec[234]|mat[234])[[:space:]]+$word[[:space:]]*[;=,)(]" \
		            source/Shaders.cpp >/dev/null 2>&1; then
			printf '   "%s" is declared as an identifier and is a GLSL reserved word\n' "$word"
			bad=$(( bad + 1 ))
		fi
	done
	[ "$bad" -eq 0 ] && printf '   none of the reserved words is used as an identifier\n'
	return "$bad"
}

step "GLSL reserved words"
reserved_words || fail "a GLSL reserved word is used as an identifier"

#---------------------------------------------------------------------------
step "GLSL: nothing WebGL2 lacks"
#---------------------------------------------------------------------------
# The fleet's browser demos run the shaders unedited in WebGL2 (GLSL ES 3.00),
# and so does Mirrorball's (demo/, mirrorball-demo.stoatworks-labs.com). These
# built-ins arrived in GLSL 4.00 / ES 3.10 and compile everywhere here but
# there.
if command grep -nE '(^|[^A-Za-z_])(findMSB|findLSB|bitCount|bitfieldExtract|bitfieldInsert|bitfieldReverse|uaddCarry|usubBorrow|umulExtended|imulExtended|frexp|ldexp|fma|textureGather|textureQueryLevels|packUnorm4x8|unpackUnorm4x8)[[:space:]]*\(' source/Shaders.cpp | command grep -vE '^[0-9]+:[[:space:]]*//' ; then
	fail "a built-in GLSL ES 3.00 does not have is in the GLSL"
fi
echo "   none"

#---------------------------------------------------------------------------
step "Shaders"
#---------------------------------------------------------------------------
tools/glslc.sh || fail "a shader does not compile"

#---------------------------------------------------------------------------
step "Demo: the browser copy of the shaders, and the .wasm's sources"
#---------------------------------------------------------------------------
# demo/ runs the plugin's own C++ as committed WebAssembly and carries its own
# copy of the GLSL; both drift quietly. This compares the GLSL character for
# character (and the order the plugin joins it in), checks every uniform each
# pass declares is set by the setter its type takes (WebGL2 drops a wrong one
# silently), and checks the .wasm's recorded inputs still hash as they did
# when demo/tools/build-wasm.sh built it (rebuilding needs emscripten).
if [[ -f demo/tools/check_shaders.py ]]; then
	python3 demo/tools/check_shaders.py || fail "the demo's copies have drifted from the plugin's"
else
	echo "   skipped: no demo/"
fi

#---------------------------------------------------------------------------
step "Submodule"
#---------------------------------------------------------------------------
if [[ ! -f external/ffgl/CMakeLists.txt ]]; then
	fail "FFGL SDK missing -- run: git submodule update --init --recursive"
fi
pin="$(git -C "$REPO/external/ffgl" rev-parse --short=7 HEAD)"
[[ "$pin" == "b1afaf9" ]] || fail "FFGL SDK at $pin, not the fleet's b1afaf9"
echo "ok   FFGL SDK pinned at $pin"

#---------------------------------------------------------------------------
step "Build (universal)"
#---------------------------------------------------------------------------
log="$( mktemp )"
cmake -B "$BUILD" -DCMAKE_BUILD_TYPE=Release >"$log" 2>&1 || { cat "$log"; fail "configure"; }
cmake --build "$BUILD" -j8 >"$log" 2>&1 || { tail -40 "$log"; fail "build"; }
# The SDK's own FFGLUtilities.cpp warns about RAND_MAX; anything else is ours.
if command grep -E 'warning:' "$log" | command grep -v 'external/ffgl' | command grep -q .; then
	command grep -E 'warning:' "$log" | command grep -v 'external/ffgl' | sed 's/^/   /'
	fail "a warning in this repo's code"
fi
rm -f "$log"
echo "ok   built, no warnings outside the SDK"
MBTEST="$BUILD/mbtest"

#---------------------------------------------------------------------------
step "Bundles"
#---------------------------------------------------------------------------
[[ -n "${OXBOW:-}" ]] || fail "OXBOW is not set: set OXBOW=/path/to/oxbow (the fleet's FFGL host probe). Nothing else checks what a host reads."
[[ -x "$OXBOW" ]] || fail "no oxbow at $OXBOW"
declared="$( sed -n 's/^[[:space:]]*VERSION \([0-9.]*\)$/\1/p' CMakeLists.txt | /usr/bin/head -1 )"
command grep -q "versionFallback = \"v$declared\"" source/StoatworksAbout.h || fail "StoatworksAbout.h's versionFallback is not v$declared"
check_bundle() {
	local name="$1" id="$2" display="$3" ffid="$4" kind="$5"
	local bundle="$BUILD/$name.bundle" binary="$BUILD/$name.bundle/Contents/MacOS/$name"
	[[ -f "$binary" ]] || fail "no binary at $binary"
	local arches; arches="$(lipo -archs "$binary")"
	[[ "$arches" == *arm64* ]]  || fail "$name: no arm64 slice (got: $arches)"
	[[ "$arches" == *x86_64* ]] || fail "$name: no x86_64 slice (got: $arches)"
	# Captured, then matched from a herestring -- never `nm ... | grep -q`: under
	# pipefail the grep's early exit SIGPIPEs nm and fails the pipeline.
	local symbols; symbols=$( nm -gU "$binary" 2>/dev/null || true )
	command grep -q '_plugMain' <<<"$symbols" || fail "$name: plugMain not exported"
	local plist="$bundle/Contents/Info.plist"
	[[ -f "$plist" ]] || fail "$name: no Info.plist"
	read_plist() { /usr/libexec/PlistBuddy -c "Print :$1" "$plist" 2>/dev/null || true; }
	[[ "$( read_plist CFBundleIdentifier )" == "$id" ]] || fail "$name: bundle id is '$( read_plist CFBundleIdentifier )'"
	[[ "$( read_plist CFBundleExecutable )" == "$name" ]] || fail "$name: CFBundleExecutable is wrong"
	[[ "$( read_plist CFBundlePackageType )" == "BNDL" ]] || fail "$name: CFBundlePackageType is not BNDL"
	[[ "$( read_plist CFBundleVersion )" == "$declared" ]] || fail "$name: plist version != CMakeLists $declared"
	codesign --force --sign - --timestamp=none "$bundle" >/dev/null 2>&1 || fail "$name: could not be ad-hoc signed"
	codesign --verify --deep --strict "$bundle" >/dev/null 2>&1 || fail "$name: the ad-hoc signature does not verify"
	echo "ok   $name: $arches, plugMain exported, $id, BNDL, v$declared, ad-hoc signed and verified"
	# What a host reads: id, name, type. The FFGL name field is char[16] and not
	# null-terminated, so only something reading it back as a host does notices
	# a truncation.
	local probe; probe="$( "$OXBOW" probe "$bundle" 2>&1 || true )"
	printf '%s\n' "$probe" | sed -n '1,3p' | sed 's/^/   /'
	command grep -q "id:          $ffid" <<<"$probe" || fail "oxbow did not read the id $ffid"
	command grep -q "name:        $display\$" <<<"$probe" || fail "oxbow did not read the name '$display'"
	command grep -q "type:        $kind" <<<"$probe" || fail "oxbow did not read the type as $kind"
	local selftest; selftest="$( "$OXBOW" selftest "$bundle" 2>&1 || true )"
	command grep -q "selftest:    PASS" <<<"$selftest" || { printf '%s\n' "$selftest" | tail -5; fail "oxbow selftest failed on $name"; }
	echo "ok   a host reads $display $ffid $kind, and oxbow selftest renders through it"
}
check_bundle "Mirrorball" "com.stoatworks.ffgl.mirrorball" "SW Mirrorball" "MR01" "source"
check_bundle "Mirror Over" "com.stoatworks.ffgl.mirrorball.over" "SW Mirror Over" "MR02" "effect"

#---------------------------------------------------------------------------
step "Checks (this Mac's GPU, 1280x720 and 320x180)"
#---------------------------------------------------------------------------
# Every claim the README makes, in the order the README makes them. Each GL
# check runs at both rasters itself. names, cues and layout need no GL context.
CHECKS="reflect area flux circles window missing rate clock sync cap alpha resize state names cues layout repeat timejump clockswitch governor construct"
for check in $CHECKS; do
	if out=$( "$MBTEST" --$check 2>&1 ); then
		printf '   ok   mbtest --%s: %s checks\n' "$check" "$( printf '%s\n' "$out" | command grep -c '^  ok' )"
	else
		printf '%s\n' "$out" | command grep -E 'FAIL' | sed 's/^/      /'
		fail "mbtest --$check"
	fi
done

#---------------------------------------------------------------------------
step "Software renderer (CI's, at 320x180)"
#---------------------------------------------------------------------------
# Apple's software renderer, which is what a GPU-less CI runner falls back
# to. Every GL check passed there at 320x180 on 2026-11-16 (AGENTS.md lists
# them with their times); this subset is the cheap ones that still cover the
# reflection, the gate's area, the photometry, the gobo's handedness, the
# Over's alpha and the GL state. The rest take a minute or more each there and
# are raster-free or run on the GPU above.
SOFTWARE="reflect area window alpha state governor"
for check in $SOFTWARE; do
	if out=$( MBTEST_RENDERER=software "$MBTEST" --$check --size 320x180 2>&1 ); then
		printf '   ok   mbtest --%s (software): %s checks\n' "$check" "$( printf '%s\n' "$out" | command grep -c '^  ok' )"
	else
		printf '%s\n' "$out" | command grep -E 'FAIL' | sed 's/^/      /'
		fail "mbtest --$check on the software renderer -- run: MBTEST_RENDERER=software $MBTEST --$check --size 320x180"
	fi
done

# The governor on the software renderer: one 720p frame at full size took 7 s
# there (2026-12-05), and Arena on a software renderer stopped answering REST
# behind siblings that did that. Every frame after the first few must stay
# within 3x of the Over handing its clip straight back (the least a frame can
# cost) plus twice the governor's budget; the first frames are the renderer
# compiling the shaders, and are reported.
if out=$( MBTEST_RENDERER=software "$MBTEST" --swcost --size 1280x720 2>&1 ); then
	printf '%s\n' "$out" | command grep -E '^  (ok|--)' | cut -c1-200 | sed 's/^/   /'
else
	printf '%s\n' "$out" | command grep -E 'FAIL' | sed 's/^/      /'
	fail "mbtest --swcost on the software renderer -- run: MBTEST_RENDERER=software $MBTEST --swcost --size 1280x720"
fi

#---------------------------------------------------------------------------
step "Offline (what a GPU-less CI could run)"
#---------------------------------------------------------------------------
"$MBTEST" --offline >/dev/null || fail "mbtest --offline"
echo "ok   mbtest --offline"

#---------------------------------------------------------------------------
step "Pipe"
#---------------------------------------------------------------------------
# The fleet's --pipe frame format, which the video renders through, for both
# plugins. Two and a half frames in must be exactly two out and a clean exit --
# a partial frame is the end of the stream, never a frame -- --film N must be N
# frames, a cue naming no parameter, a --set that is not a number or an option
# and a --set of nan must be refused, an option set by its name accepted, and a
# reader that hangs up must end the run with exit 1, not SIGPIPE's silent 141.
frame=$(( 64 * 36 * 4 ))
raw=$( mktemp ); cues=$( mktemp ); out=$( mktemp )
for flavour in "" "--over"; do
	label=${flavour:-source}
	/usr/bin/head -c $(( frame * 5 / 2 )) /dev/zero > "$raw"
	status=0
	"$MBTEST" $flavour --pipe --size 64x36 < "$raw" > "$out" 2>/dev/null || status=$?
	got=$( wc -c < "$out" | tr -d ' ' )
	[[ "$status" -eq 0 && "$got" == "$(( frame * 2 ))" ]] \
		|| fail "$label: 2.5 frames in gave $got bytes out (want $(( frame * 2 ))), exit $status"
	status=0
	"$MBTEST" $flavour --film 3 --size 64x36 > "$out" 2>/dev/null || status=$?
	got=$( wc -c < "$out" | tr -d ' ' )
	[[ "$status" -eq 0 && "$got" == "$(( frame * 3 ))" ]] || fail "$label: --film 3 gave $got bytes, exit $status"
	# Read from a file, not a pipe: a writer killed by SIGPIPE would fail the
	# pipeline whatever mbtest did, and the refusal would pass for the wrong reason.
	printf '0 No Such Control 0.5\n' > "$cues"
	status=0
	"$MBTEST" $flavour --pipe --size 64x36 --script "$cues" < "$raw" >/dev/null 2>&1 || status=$?
	[[ "$status" -eq 2 ]] || fail "$label: a cue naming no parameter gave exit $status, not 2"
	for refused in "Gobo=Spiral" "Diameter=big" "Diameter=nan" "Diameter=0.5x"; do
		status=0
		"$MBTEST" $flavour --film 1 --size 64x36 --set "$refused" >/dev/null 2>&1 || status=$?
		[[ "$status" -eq 2 ]] || fail "$label: --set '$refused' gave exit $status, not 2"
	done
	status=0
	"$MBTEST" $flavour --film 1 --size 64x36 --set "Gobo=Star" --set "Colour=Amber" >/dev/null 2>&1 || status=$?
	[[ "$status" -eq 0 ]] || fail "$label: --set 'Gobo=Star' 'Colour=Amber' (options by name) gave exit $status"
	/usr/bin/head -c $(( frame * 20 )) /dev/zero > "$raw"
	set +e
	"$MBTEST" $flavour --pipe --size 64x36 < "$raw" 2>/dev/null | /usr/bin/head -c 1 >/dev/null
	s1=${PIPESTATUS[0]}
	"$MBTEST" $flavour --film 20 --size 64x36 2>/dev/null | /usr/bin/head -c 1 >/dev/null
	s2=${PIPESTATUS[0]}
	set -e
	[[ "$s1" -eq 1 && "$s2" -eq 1 ]] || fail "$label: a closed stdout gave exit $s1 (--pipe), $s2 (--film), not 1"
	echo "ok   $label: 2.5 frames in, exactly 2 out; --film 3 is 3; a bad cue, a bad option, a non-number and nan refused (exit 2); options by name accepted; | head -c 1 exits 1, not 141"
done
rm -f "$raw" "$cues" "$out"

#---------------------------------------------------------------------------
step "Resolume's demo clips"
#---------------------------------------------------------------------------
# The Over's alpha on the two DXV clips with real transparency, both modes,
# with white painted under every transparent pixel; then the measurement the
# Over's Exposure default was set from, which fails if the binary's default
# is not what the clips give.
# (pipefail: a failing python fails the pipeline, so `|| fail` sees it.)
python3 -I tools/clips.py alpha --build "$BUILD" | sed 's/^/   /' || fail "tools/clips.py alpha"
python3 -I tools/clips.py defaults --build "$BUILD" | tail -4 | sed 's/^/   /' || fail "tools/clips.py defaults"

#---------------------------------------------------------------------------
step "Negative controls"
#---------------------------------------------------------------------------
# Every check above, against a model that is deliberately wrong, required to
# FAIL. A check that cannot fail is not a check.
if out=$( "$MBTEST" --negative 2>&1 ); then
	printf '%s\n' "$out" | command grep -E '^negative controls' | sed 's/^/   /'
else
	printf '%s\n' "$out" | command grep -E 'PASSED against' | sed 's/^/      /'
	fail "a negative control went undetected"
fi

#---------------------------------------------------------------------------
step "Mutants"
#---------------------------------------------------------------------------
tools/mutate.sh | command grep -E '^== mutant|^   (ok|FAIL)|^mutants' || fail "a mutant survived"

#---------------------------------------------------------------------------
step "Dead controls"
#---------------------------------------------------------------------------
# The only thing that catches a uniform whose name does not match the C++.
python3 -I tools/sweep.py --build "$BUILD" || fail "a dead control"

#---------------------------------------------------------------------------
# Arena presets: the XML compiled into the plugin (presets/arena/**.xml) must be
# what presets/arena.json says, built by the fleet kit in
# stoatworks-backend/resolume-presets. The kit lives outside this repo, so a
# machine without the backend checkout skips the check.
#---------------------------------------------------------------------------
step "Arena presets"
KIT="${ARENA_PRESETS_KIT:-$HOME/Projects/infrastructure/stoatworks-backend/resolume-presets/arena_presets.py}"
if [[ ! -f "$KIT" ]]; then
	printf '   skipped: no kit at %s -- presets/arena/**.xml is UNCHECKED\n' "$KIT"
elif python3 "$KIT" build . --check >/dev/null 2>&1; then
	printf '   ok   presets/arena/**.xml agrees with presets/arena.json\n'
else
	fail "presets/arena/**.xml is stale: run $KIT build ."
fi

#---------------------------------------------------------------------------
step "Cost"
#---------------------------------------------------------------------------
"$MBTEST" --bench

printf '\n\033[32mall green\033[0m\n'
