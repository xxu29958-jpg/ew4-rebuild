# 构建与取证工具

当前可构建内容是 C++ 原版存档头部取证器，不是独立游戏发行版。只依赖 C++20 标准库，没有链接原厂库。

## Windows

在项目目录执行，CMake 3.22+、Visual Studio 2022 C++ 与 Windows SDK 已在本机验证：

```powershell
cmake -S . -B ../../work/ew4-build/host -G "Visual Studio 17 2022" -A x64
cmake --build ../../work/ew4-build/host --config Release
ctest --test-dir ../../work/ew4-build/host -C Release --output-on-failure
../../work/ew4-build/host/Release/ew4-inspect.exe <保存的原版.sav>
```

本机 CMake 不在 PATH，实际可执行文件为 `C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe`，ctest 同目录。

## Android 原生测试工具

用 NDK 26.3.11579264 的 `build/cmake/android.toolchain.cmake`、Ninja、C++ 静态标准库，已分别编译 x86_64 与 arm64-v8a，暂用 API 26 作为取证工具目标，不等于独立游戏最低兼容版本已裁决。

```powershell
cmake -S . -B ../../work/ew4-build/android-x86_64 -G Ninja `
  -DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake `
  -DANDROID_ABI=x86_64 -DANDROID_PLATFORM=android-26 `
  -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release
cmake --build ../../work/ew4-build/android-x86_64
```

本机 Ninja 为 `C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe`，不在 PATH 时传 `-DCMAKE_MAKE_PROGRAM=...`。将 ABI 改为 `arm64-v8a` 并使用另一 build 目录可编译物理手机测试。

`ew4-inspect` 和 `save-header-test` 是命令行 ELF，显式选定 adb 序列号后可推到专用 `/data/local/tmp` 目录运行。物理手机只执行内嵌合成/头部样本测试，不访问原游戏私有目录。不要借此 root 手机或替换原版。

## Python 取证

使用 Python 3.11 标准库，无第三方包：

```powershell
python tools/capture_baseline.py --adb <adb.exe> --serial <明确序列号> --output <全新目录>
python tools/inventory_content.py <原始base.apk> <全新inventory.json>
```

工具保留失败并拒绝覆盖已有目标。内容清点只表示包内数据，不替代运行时可访问性核验。
