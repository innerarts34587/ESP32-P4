#!/bin/bash
# 不用 Gradle，直接用 SDK 工具编译。输出 android-app/build/keymapper.apk
set -eo pipefail
cd "$(dirname "$0")"
T="$(cd .. && pwd)/.tools/android"; BT=$T/bt/android-14; JAR=$T/platform/android-34/android.jar
export JAVA_HOME=$T/jdk/Contents/Home PATH="$T/jdk/Contents/Home/bin:$PATH"
KEY=../.tools/android/debug.keystore          # 换掉这个档案后，手机上的旧版要先卸载才能安装
[ -f $KEY ] || keytool -genkeypair -keystore $KEY -storepass android -keypass android -alias key -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Debug" 2>/dev/null
rm -rf build; mkdir -p build/gen build/classes
# 换包名（Move.java）：平常编新包名；PKG=com.diy.keymapper ./build.sh 编旧包名的过渡版（固定 2.9.9，不再跟著升版）
PKG=${PKG:-com.hyc.computer}; VER=()
if [ "$PKG" = com.diy.keymapper ]; then VER=(--version-code 50 --version-name 2.9.9 --replace-version); fi
sed "s/android:authorities=\"com\.diy\.keymapper/android:authorities=\"$PKG/" AndroidManifest.xml > build/AndroidManifest.xml
# 测试版：TEST_FW_B=完整固件.bin TEST_NAME=2.7.7-测试1 ./build.sh，固件包进 APK，烧录页直接用它
TEST=()
if [ -n "$TEST_FW_B" ]; then mkdir -p build/assets; cp "$TEST_FW_B" build/assets/test_b.bin; TEST=(-A build/assets --version-name "$TEST_NAME" --replace-version); fi
$BT/aapt2 compile --dir res -o build/res.zip
$BT/aapt2 link -I $JAR --manifest build/AndroidManifest.xml --rename-manifest-package "$PKG" ${VER[@]+"${VER[@]}"} --java build/gen -o build/base.apk ${TEST[@]+"${TEST[@]}"} build/res.zip
javac -nowarn -Xlint:-options -encoding UTF-8 -source 11 -target 11 -classpath $JAR -d build/classes $(find src build/gen -name '*.java')
$BT/d8 --min-api 26 --lib $JAR --output build $(find build/classes -name '*.class')
(cd build && zip -q base.apk classes.dex)
$BT/zipalign -f 4 build/base.apk build/aligned.apk
$BT/apksigner sign --ks $KEY --ks-pass pass:android --out build/keymapper.apk build/aligned.apk
$BT/apksigner verify build/keymapper.apk && ls -lh build/keymapper.apk
