#!/bin/sh
# AcetyleneC end-to-end test suite. Run from the repository root:
#   sh tests/run-tests.sh
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN="$ROOT/build/bin"
TARGET=${ACETYLENE_TEST_TARGET:-s60v5}
SDK="$ROOT/sdk/targets/$TARGET"
mkdir -p "$ROOT/.cache/tests"
WORK=$(mktemp -d "$ROOT/.cache/tests/run-XXXXXX") || exit 1
PASS=0
FAIL=0

ok() {
    PASS=$((PASS + 1))
    printf 'PASS  %s\n' "$1"
}

bad() {
    FAIL=$((FAIL + 1))
    printf 'FAIL  %s\n' "$1"
    [ $# -gt 1 ] && printf '      %s\n' "$2"
}

check() {
    if [ "$2" = "0" ]; then ok "$1"; else bad "$1" "${3:-}"; fi
}

pe32() {
    python -c "
import struct,sys
d=open(sys.argv[1],'rb').read(512)
off=struct.unpack_from('<I',d,0x3c)[0]
sys.exit(0 if struct.unpack_from('<H',d,off+4)[0]==0x14c else 1)" "$1"
}

elf_arm() {
    python -c "
import struct,sys
d=open(sys.argv[1],'rb').read()
sys.exit(0 if d[:4]==b'\x7fELF' and struct.unpack_from('<H',d,18)[0]==40 else 1)" "$1"
}

e32_ok() {
    python -c "
import struct,sys
d=open(sys.argv[1],'rb').read()
sys.exit(0 if len(d)>0x9c and d[0x10:0x14]==b'EPOC' else 1)" "$1"
}

echo '== toolchain binaries =='
for t in AcetyleneC acetylene-cc acetylene-ld acetylene-cxx acetylene-pe acetylene-makekeys acetylene-sis; do
    if [ -f "$BIN/$t.exe" ]; then
        pe32 "$BIN/$t.exe" && ok "$t.exe exists and is 32-bit PE" || bad "$t.exe is not 32-bit PE"
    else
        bad "$t.exe missing"
    fi
done

echo '== C compiler =='
cat > "$WORK/hello.c" <<'EOF'
#include <acetylene/e32c.h>
#include <stdio.h>
static TInt Add(TInt a, TInt b) { return a + b; }
GLDEF_C TInt E32Main(void)
{
    printf("sum=%d\n", (int)Add(20, 22));
    return Add(1, 2);
}
EOF
"$BIN/acetylene-cc.exe" -I "$ROOT/sdk/include" -I "$ROOT/sdk/include/tcc" -c "$WORK/hello.c" -o "$WORK/hello.o" 2>"$WORK/cc.log"
check "compile hello.c to ARM object" $? "$(cat "$WORK/cc.log")"
elf_arm "$WORK/hello.o" && ok "object is ELF32 for EM_ARM" || bad "object machine mismatch"

echo '== native E32 linker =='
"$BIN/acetylene-cc.exe" -nostdinc -c "$ROOT/sdk/runtime/startup.c" -o "$WORK/startup.o"
check "compile the EKA2 entry point" $?
link_exe() {
    out=$1
    shift
    "$BIN/acetylene-ld.exe" --map -L "$SDK/imports" -o "$WORK/$out.elf" --e32 "$WORK/$out.e32" --uid3 0xe0000101 "$WORK/startup.o" "$@" -lestlib -leuser -ldrtaeabi
}
for target in s60v30 s60v31 s60v32 s60v5; do
    SDK="$ROOT/sdk/targets/$target"
    link_exe "hello_$target" "$WORK/hello.o" && python -I "$ROOT/tests/check-e32.py" "$WORK/hello_$target.e32" estlib euser drtaeabi
    check "$target writes an E32 with resolved ordinals from all three DLLs" $?
done
SDK="$ROOT/sdk/targets/$TARGET"
link_exe hello "$WORK/hello.o" && elf_arm "$WORK/hello.elf" && e32_ok "$WORK/hello.e32"
check "link a runnable image and companion ELF" $?

echo '== C++ subset =='
cat > "$WORK/counter.cpp" <<'EOF'
class Counter
{
public:
    TInt m_value;
    Counter();
    TInt Get();
    void Add(TInt amount);
};

Counter::Counter()
{
    m_value = 0;
}

TInt Counter::Get()
{
    return m_value;
}

void Counter::Add(TInt amount)
{
    m_value = m_value + amount;
}

GLDEF_C TInt E32Main()
{
    Counter c;
    c.Add(7);
    return c.Get();
}
EOF
"$BIN/acetylene-cxx.exe" "$WORK/counter.cpp" -o "$WORK/counter.c" >"$WORK/cxx.log" 2>&1
check "acetylene-cxx translates the class" $? "$(cat "$WORK/cxx.log")"
grep -q "_ZN7Counter3GetEv" "$WORK/counter.c" && ok "Itanium mangling emitted (_ZN7Counter3GetEv)" || bad "mangling missing"
grep -q "self->m_value" "$WORK/counter.c" && ok "member access rewritten to self->" || bad "member rewrite missing"
"$BIN/acetylene-cc.exe" -I "$ROOT/sdk/include" -I "$ROOT/sdk/include/tcc" -c "$WORK/counter.c" -o "$WORK/counter.o" 2>"$WORK/cxx_cc.log"
check "translated C++ output compiles with TCC" $? "$(cat "$WORK/cxx_cc.log")"
link_exe counter "$WORK/counter.o" >"$WORK/cxx_ld.log" 2>&1
check "C++ object links into ARM image" $? "$(cat "$WORK/cxx_ld.log")"

cat > "$WORK/point.cpp" <<'EOF'
class Point
{
public:
    TInt m_x;
    TInt m_y;
    Point();
    void Move(TInt dx, TInt dy);
    TInt Sum();
};

Point::Point()
{
    m_x = 0;
    m_y = 0;
}

void Point::Move(TInt dx, TInt dy)
{
    this->m_x = this->m_x + dx;
    this->m_y = this->m_y + dy;
}

TInt Point::Sum()
{
    return this->m_x + this->m_y;
}

GLDEF_C TInt E32Main()
{
    Point *p = new Point;
    p->Move(3, 4);
    TInt r = p->Sum();
    delete p;
    return r;
}
EOF
"$BIN/acetylene-cxx.exe" "$WORK/point.cpp" -o "$WORK/point.c" >"$WORK/point_cxx.log" 2>&1
check "C++ new/delete/this-> translate" $? "$(cat "$WORK/point_cxx.log")"
grep -q "ac_new_Point()" "$WORK/point.c" && ok "new emits the constructor helper" || bad "new not rewritten"
grep -q "free(p)" "$WORK/point.c" && ok "delete emits free()" || bad "delete not rewritten"
grep -q "self->m_x" "$WORK/point.c" && ok "this-> becomes self->" || bad "this-> not rewritten"
"$BIN/acetylene-cc.exe" -I "$ROOT/sdk/include" -I "$ROOT/sdk/include/tcc" -c "$WORK/point.c" -o "$WORK/point.o" 2>"$WORK/point_cc.log"
check "translated new/delete code compiles" $? "$(cat "$WORK/point_cc.log")"
link_exe point "$WORK/point.o" >"$WORK/point_ld.log" 2>&1
check "new/delete object links" $? "$(cat "$WORK/point_ld.log")"

echo '== DLL =='
cat > "$WORK/plugin.c" <<'EOF'
#include <acetylene/e32c.h>
GLDEF_C TInt E32Dll(TInt aReason)
{
    return KErrNone;
}
TInt PluginValue(void)
{
    return 7;
}
EOF
"$BIN/acetylene-cc.exe" -I "$ROOT/sdk/include" -I "$ROOT/sdk/include/tcc" -c "$WORK/plugin.c" -o "$WORK/plugin.o" 2>"$WORK/dll_cc.log"
"$BIN/acetylene-ld.exe" --dll -o "$WORK/plugin.elf" --e32 "$WORK/plugin.e32" --def "$WORK/plugin.def" --dso "$WORK/plugin.dso" --linkas 'plugin{000a0000}[e0000102].dll' --uid3 0xe0000102 "$WORK/plugin.o" && python -I "$ROOT/tests/check-e32.py" "$WORK/plugin.e32"
check "write DLL image, DEF and import DSO" $?
python -I "$ROOT/tools/import-ordinals.py" "$WORK" "$WORK/maps" && grep -q '^1 F PluginValue' "$WORK/maps/plugin.imports"
check "generated import DSO preserves exported ordinals" $?

echo '== certificates =='
"$BIN/acetylene-makekeys.exe" -dsa -name "AcetyleneC Test" "$WORK/dev.cer" "$WORK/dev.key" >"$WORK/keys.log" 2>&1
check "DSA certificate generated" $? "$(cat "$WORK/keys.log")"
grep -q "BEGIN CERTIFICATE" "$WORK/dev.cer" && ok "certificate is PEM" || bad "certificate not PEM"
grep -q "BEGIN DSA PRIVATE KEY" "$WORK/dev.key" && ok "key is a DSA private key" || bad "key format wrong"
python - "$WORK/dev.cer" <<'EOF'
import base64, re, sys, hashlib
t = open(sys.argv[1], 'rb').read().decode('latin1')
b = ''.join(re.findall(r'^[A-Za-z0-9+/=]+$', t, re.M))
d = base64.b64decode(b)
def tlv(d, i):
    tag = d[i]; i += 1; l = d[i]; i += 1
    if l & 0x80:
        n = l & 0x7f; l = int.from_bytes(d[i:i + n], 'big'); i += n
    return tag, i, l
tag, i, l = tlv(d, 0)
tbs_start = i
tag, j, ll = tlv(d, i)
ok = d[0] == 0x30 and ll > 100
sys.exit(0 if ok else 1)
EOF
check "certificate DER is well formed" $?

echo '== SISX =='
cat > "$WORK/hello.pkg" <<'EOF'
&EN
#{"AcetyleneTest"},(0xE0000101),1,0,0
%{"AcetyleneC"}
:"AcetyleneC"
"hello.e32"-"!:\sys\bin\hello.exe"
EOF
"$BIN/acetylene-sis.exe" -pkg "$WORK/hello.pkg" -o "$WORK/hello.sisx" && python -I "$ROOT/tests/check-sisx.py" "$WORK/hello.sisx" "$WORK/hello.pkg"
check "unsigned package payload and CRCs" $?
for algorithm in dsa rsa; do
    if [ "$algorithm" = rsa ]; then
        "$BIN/acetylene-makekeys.exe" -rsa "$WORK/rsa.cer" "$WORK/rsa.key" || exit 1
        identity=rsa
    else
        identity=dev
    fi
    "$BIN/acetylene-sis.exe" -pkg "$WORK/hello.pkg" -o "$WORK/$algorithm.sisx" -sign "$WORK/$identity.cer" "$WORK/$identity.key" && python -I "$ROOT/tests/check-sisx.py" "$WORK/$algorithm.sisx" "$WORK/hello.pkg" --signed
    check "$algorithm signature verifies independently and covers the payload hashes" $?
done
echo '== crypto primitives =='
(cd "$WORK" && "$BIN/acetylene-makekeys.exe" --selftest) >"$WORK/selftest.log" 2>&1
check "crypto selftest runs" $? "$(cat "$WORK/selftest.log")"
grep -q "verify=OK" "$WORK/selftest.log" && ok "RSA sign/verify round-trip" || bad "RSA round-trip failed"
grep -q "sha1(abc)=a9993e364706" "$WORK/selftest.log" && ok "SHA-1 matches the known vector" || bad "SHA-1 mismatch"
grep -q "sha256(abc)=ba7816bf" "$WORK/selftest.log" && ok "SHA-256 matches the known vector" || bad "SHA-256 mismatch"

echo '== multi-file project =='
cat > "$WORK/one.c" <<'EOF'
#include <acetylene/e32c.h>
TInt Helper(TInt v) { return v + 2; }
EOF
cat > "$WORK/two.c" <<'EOF'
#include <acetylene/e32c.h>
extern TInt Helper(TInt v);
GLDEF_C TInt E32Main(void) { return Helper(40); }
EOF
"$BIN/acetylene-cc.exe" -I "$ROOT/sdk/include" -I "$ROOT/sdk/include/tcc" -c "$WORK/one.c" -o "$WORK/one.o" 2>"$WORK/mf1.log"
"$BIN/acetylene-cc.exe" -I "$ROOT/sdk/include" -I "$ROOT/sdk/include/tcc" -c "$WORK/two.c" -o "$WORK/two.o" 2>"$WORK/mf2.log"
check "two translation units compile" $?
link_exe multi "$WORK/one.o" "$WORK/two.o" >"$WORK/mf3.log" 2>&1
check "both objects link together" $? "$(cat "$WORK/mf3.log")"

echo '== plugin system =='
for p in autocomplete imageviewer jsonlint mcp; do
    dll="$ROOT/plugins/$p/$p.dll"
    if [ -f "$dll" ]; then
        pe32 "$dll" && ok "$p.dll is a 32-bit PE" || bad "$p.dll is not a 32-bit PE"
    else
        bad "$p.dll missing, run build/build-plugins.sh"
    fi
done

"$BIN/plugin-host.exe" "$ROOT/plugins/autocomplete" probe >"$WORK/pl_auto.log" 2>&1
check "autocomplete plugin initialises" $? "$(tail -3 "$WORK/pl_auto.log")"
grep -q "cand TInt64" "$WORK/pl_auto.log" && ok "autocomplete suggests TInt64 for TIn" || bad "autocomplete suggestion missing"

"$BIN/plugin-host.exe" "$ROOT/plugins/imageviewer" probe >"$WORK/pl_view.log" 2>&1
check "image viewer plugin initialises" $? "$(tail -3 "$WORK/pl_view.log")"
grep -q "viewers: .png .jpg .jpeg .bmp .gif" "$WORK/pl_view.log" && ok "image viewer claims png/jpg/bmp/gif" || bad "image viewer extensions missing"

"$BIN/plugin-host.exe" "$ROOT/plugins/jsonlint" probe >"$WORK/pl_json.log" 2>&1
check "json linter accepts valid JSON" $? "$(tail -3 "$WORK/pl_json.log")"
grep -q "diag sev=1 line=0 col=8 expected string" "$WORK/pl_json.log" && ok "json linter reports the error position" || bad "json linter error position wrong"

ACETYLENE_MCP_PORT=8799 "$BIN/plugin-host.exe" "$ROOT/plugins/mcp" serve 14 >"$WORK/pl_mcp.log" 2>&1 &
MCP_PID=$!
python -I "$ROOT/tests/mcp-probe.py" 8799 >"$WORK/mcp_probe.log" 2>&1
MCP_RC=$?
kill $MCP_PID 2>/dev/null
wait $MCP_PID 2>/dev/null
check "MCP server serves a client over TCP" $MCP_RC "$(cat "$WORK/mcp_probe.log")"

ACETYLENE_MCP_PORT=8800 "$BIN/plugin-host.exe" "$ROOT/plugins/mcp" serve 10 >"$WORK/pl_mcp2.log" 2>&1 &
BRIDGE_PID=$!
sleep 1
printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}\n' | "$BIN/acetylene-mcp-stdio.exe" 8800 >"$WORK/bridge.log" 2>&1
check "stdio bridge relays JSON-RPC" $? "$(cat "$WORK/bridge.log")"
grep -q '"name":"acetylene-ide"' "$WORK/bridge.log" && ok "stdio bridge returns the server identity" || bad "bridge response wrong"
kill $BRIDGE_PID 2>/dev/null
wait $BRIDGE_PID 2>/dev/null

echo '== legacy EPOC targets =='
for t in s60v1 s60v2 s80 uiq21; do
    L="$ROOT/sdk/targets/$t"
    if [ ! -d "$L/lib" ] || [ -z "$(ls "$L/lib" 2>/dev/null)" ]; then
        bad "$t library set missing"
        continue
    fi
    "$BIN/acetylene-cc.exe" -I "$ROOT/sdk/include" -I "$ROOT/sdk/include/tcc" -c "$ROOT/examples/hello/hello.c" -o "$WORK/lg_$t.o" 2>"$WORK/lg_$t.log"
    "$BIN/acetylene-cc.exe" -I "$ROOT/sdk/include" -I "$ROOT/sdk/include/tcc" -c "$ROOT/sdk/runtime/e32main_shim_legacy.c" -o "$WORK/lgs_$t.o" 2>>"$WORK/lg_$t.log"
    check "$t sources compile" $? "$(tail -3 "$WORK/lg_$t.log")"
    "$BIN/acetylene-pe.exe" -o "$WORK/lg_$t.app" "$WORK/lg_$t.o" "$WORK/lgs_$t.o"         -entry _E32Startup -uid1 0x100039CE -uid2 0xE0000001 -uid3 0         -heap 0x1000 0x100000 -stack 0x2000         -L "$L/lib" -leexe -lecrt0 -lestlib -leuser >>"$WORK/lg_$t.log" 2>&1
    check "$t links a legacy EPOC image" $? "$(tail -3 "$WORK/lg_$t.log")"
    python -I "$ROOT/tests/check-epoc.py" "$WORK/lg_$t.app" >"$WORK/lgchk_$t.log" 2>&1
    check "$t image passes the EPOC structure check" $? "$(cat "$WORK/lgchk_$t.log")"
done

printf '\n%d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" = 0 ]
