# frontLampSW_modified


BVE5/6 前照灯插件。基于仙ナセ氏「前照灯・減光SWプラグイン」改造。

https://www.sennase.net/bve/plugin/



## 功能

- 关断、弱光灯、强光灯，各一个键控制。
- 按键音效。
- 键位、 panel 接口、Sound 索引均可在 `frontLampSW.ini` 中修改。



## 配置文件

```ini
[Keys]
Off=J
LowBeam=K
HighBeam=L

[Panel]
; 灯光效果接口
LowBeam=221
HighBeam=220
; 灯光模式指示，关断=0，弱光=1，强光=2
Mode=222

[Sound]
; 按键按下音效的 ATS Sound 索引，`-1`禁用
KeyDown=-1
; 按键松开音效
KeyUp=-1
```


## 编译

使用 Visual Studio 2022 打开 `frontLampSW.sln`，选择：

| 配置 | 平台 | 输出 |
|---|---|---|
| Release | Win32 | `bin\Win32\Release\frontLampSW.dll` |
| Release | x64 | `bin\x64\Release\frontLampSW_x64.dll` |

工程使用 MSVC v143 工具集。构建后自动复制 INI 到输出目录。

