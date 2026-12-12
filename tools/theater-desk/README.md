# Windows 战区试玩客户端

这是一份 Win32 战区命令窗口，使用启用版的运行库、移动与攻击查询、可见性、权威结算和双副本存档。窗口内显示的是 1805 多瑙河挑战。它提供选兵、移动、攻击、回合推进和存读档。完整经济、外交及其他模式的界面在 Android 客户端中。窗口不生成地图或创建新战役。

## 构建

构建时把检出的短提交号嵌入窗口标题。使用 x64 MSVC 开发环境，先执行项目磁盘预检，指定空的外部构建目录为 `$build`，可写的独立交付目录为 `$stage`，项目根目录为 `$repo`。本地受控资源与存档不随源码分发。

```powershell
cmake -S $repo -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release -DEW4_1805_CANDIDATE=ON
cmake --build $build --target ew4_presentation ew4_runtime ew4_persistence ew4_content ew4_reference ew4_rules
$revision = git -C $repo rev-parse --short HEAD
cl.exe ('/DEW4_DESK_ENGINE=L"' + $revision + '"') /nologo /DWIN32 /D_WINDOWS /EHsc /O2 /Ob2 /DNDEBUG /std:c++20 /MD /W4 /WX /utf-8 /DEW4_1805_CANDIDATE=1 "/I$repo/src" "/I$repo/tools" "/Fo$stage/desk.obj" "/Fe$stage/TheaterDesk.exe" "$repo/tools/theater-desk/desk.cpp" "$build/ew4_presentation.lib" user32.lib gdi32.lib "$build/ew4_runtime.lib" "$build/ew4_persistence.lib" "$build/ew4_content.lib" "$build/ew4_reference.lib" "$build/ew4_rules.lib" /link /SUBSYSTEM:WINDOWS
```

在程序旁放置已验证的 `challenge.ew4save`，以及匹配的 `assets/content-id.txt` 和 `assets/combat-catalog.txt`。需要 x64 VC++ 运行库。请从可写目录直接启动 `TheaterDesk.exe`。三个档各自从起点开始，自动存档在程序旁的 `progress/slot-N`。启动默认读取一号档，切换到其他档可继续各自的尝试。保留旧进度时请解压到新目录。

## 验证

可在启动窗口前为当前进程设置 `$env:EW4_DESK_RECEIPT='1'`。窗口关闭后，`progress/activation.log` 追加每种速度、每个席位在本次运行中首次触发的 U 评审和 G 场事件，以及当时的有效掩码。该变量只控制日志，不影响算法启用。记录不含地图、命令或分值，也不能证明 U 已经入选或执行。

在起点用奥军 6797 攻击 6798，或转向 7230。下一回合再决定是否继续反击。右键查看可见地块，方向键平移，Tab 切换部队。无人操作的战区依照同一规则自主推进。可用普通与快进按钮切换推进方式。战况应允许变化。

固定起点 SHA-256 为 `990a2b4295c2a9cedd39563068d44c2e6cd3abe053e5b386b252516dc7600a27`。使用同版本 `ew4-playthrough resume-world-scene`，从相同初态分别输入 `attack 6797 6798` 或 `move 6797 7230`，再输入 `next` 与 `frame city2 6797 6806`。比较解码的 GameState，包括三条随机流，略过文件自身的存档代次。守城的普通、快进、冷读，撤退的快进，及第二回合再次主动攻击后推进至第三回合，均与实际窗口一致。未用占城或某一特定打法作为回归断言。
