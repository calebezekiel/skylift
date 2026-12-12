#!/bin/sh
# Builds the Mac installer: tools/make-installer.sh <Ascend.vst3> <Ascend.component> <out.pkg>
# Used by the CI and locally. Before installing it removes every old Ascend and Skylift (VST3 + AU)
# in /Library and in the user's ~/Library, and the bundles are not relocatable, so the new build
# always lands in /Library/Audio/Plug-Ins and is the one the DAW loads. (0.9 lesson: a relocatable
# VST3 followed an old copy to another folder and never reached /Library.)
set -e
VST3="$1"; AU="$2"; OUT="$3"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
V=$(sed -n 's/^project(Skylift VERSION \([0-9.]*\)).*/\1/p' "$ROOT/CMakeLists.txt")
D=$(mktemp -d); mkdir -p "$D/root/vst3" "$D/root/au" "$D/scripts"
cp -R "$VST3" "$D/root/vst3/"
cp -R "$AU" "$D/root/au/"
cat > "$D/scripts/preinstall" <<'PRE'
#!/bin/sh
U=$(stat -f %Su /dev/console); H=$(dscl . -read "/Users/$U" NFSHomeDirectory 2>/dev/null | awk '{print $2}')
for base in "/Library/Audio/Plug-Ins" "$H/Library/Audio/Plug-Ins"; do
  [ -n "$base" ] || continue
  for n in Ascend Skylift; do rm -rf "$base/VST3/$n.vst3" "$base/Components/$n.component"; done
done
exit 0
PRE
cat > "$D/scripts/postinstall" <<'POST'
#!/bin/sh
killall -9 AudioComponentRegistrar 2>/dev/null   # Logic / GarageBand see the new AU right away
exit 0
POST
chmod +x "$D/scripts/preinstall" "$D/scripts/postinstall"
cd "$D"
for k in vst3 au; do pkgbuild --analyze --root root/$k $k.plist >/dev/null; plutil -replace 0.BundleIsRelocatable -bool NO $k.plist; done
pkgbuild --quiet --root root/vst3 --component-plist vst3.plist --scripts scripts --identifier com.ascend.ascend.vst3 --version "$V" --install-location /Library/Audio/Plug-Ins/VST3 vst3.pkg
mkdir -p scripts-au; cp scripts/postinstall scripts-au/
pkgbuild --quiet --root root/au --component-plist au.plist --scripts scripts-au --identifier com.ascend.ascend.au --version "$V" --install-location /Library/Audio/Plug-Ins/Components au.pkg
cd - >/dev/null
productbuild --quiet --package "$D/vst3.pkg" --package "$D/au.pkg" "$OUT"
rm -rf "$D"
echo "Ascend $V Mac installer: $OUT"
