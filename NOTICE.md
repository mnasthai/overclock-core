# 版权与许可说明

本发布包主体以 **MIT** 许可发布（见 `LICENSE`）。**本包保留了完整的转播视觉与音效体验，但其中部分第三方美术与音效素材不在 MIT 许可范围内**。请务必阅读下表并在再分发时同时保留 `NOTICE.md` 与 `LICENSE`。

## 覆盖范围

| 内容 | 路径 | 许可 |
|---|---|---|
| C++ 裁判、陪练 Bot、选手工位模板、工具与测试、Godot 脚本与着色器 | `core/` `bots/` `contestant_workspace/` `tools/` `tests/` `viewer/*.gd` `viewer/*.gdshader` | MIT |
| 玩法说明、规则文档、地图与样例回放 | `docs/` `maps/` `replays/` | MIT |
| S01 赛季数据、选手封盘答卷、淘汰赛回放 | `season-s01/` | MIT |
| 自建 3D 模型与通用机架插画 | `viewer/assets/models/` `viewer/assets/portraits/{light,std,heavy}.png` | MIT |
| 角色转播头像与脚下投影 | `viewer/assets/portraits/*.png`（除 `light.png`、`std.png`、`heavy.png`） | **不适用 MIT**，见下 |
| 本地比赛原制作音效组 | `viewer/assets/sfx/` | **不适用 MIT**，见下 |

---

## 第三方素材与限制条款

### 1. 角色立绘重制头像与脚下投影（非 MIT）

包内不含任何原始立绘源文件。`viewer/assets/portraits/` 下的角色转播头像（`astra.png`、`sol.png`、`fable.png`、`opus.png`、`gemini_*.png`、`grok.png`、`glm.png`、`deepseek.png`、`kimi.png`、`qwen.png`、`mimo.png`、`doubao.png`）与脚下投影（`*-floor.png`）是在下列作者原画基础上的重制，**仅随本包用于本赛事回放的展示与分发**：

- 角色形象设计参考：小叶子XIYZ（B 站）
- 美术和制作：喵了个猫了个咪了个猫

这些文件**不在 MIT 许可范围内**。若要单独再分发、二次创作或用于商业用途，请先向原作者取得授权。

### 2. 比赛原制作音效组（非 MIT）与 CC0 替代方案

本包 `viewer/assets/sfx/` 保留了原转播工程整理的 26 个音效文件，以便解压后即可体验完整的赛事转播视听效果。这组文件沿用各自原素材的授权条件，**不在 MIT 许可范围内**。

如需完全开源/可商用的 **CC0 1.0** 替代音效，可下载 [Kenney](https://kenney.nl) 的以下三套免费 CC0 1.0 音频包后，使用随附脚本 `tools/build_sfx.py` 一键重建并替换 `viewer/assets/sfx/`：

- [Sci-Fi Sounds](https://kenney.nl/assets/sci-fi-sounds)
- [Impact Sounds](https://kenney.nl/assets/impact-sounds)
- [Interface Sounds](https://kenney.nl/assets/interface-sounds)

```powershell
python tools/build_sfx.py --src <解压后的Kenney音频目录> --out viewer/assets/sfx
```

### 3. 如何快速裁剪为纯 MIT 仓库

如果你希望基于本包二次分发纯 MIT 内容，只需：
1. 删除 `viewer/assets/portraits/` 下除 `light.png`、`std.png`、`heavy.png`、`pilots.json`、`ART.md`（及对应 `.import`）之外的 PNG；
2. 删除 `viewer/assets/sfx/` 下的原音效文件（或按上文替换为 Kenney CC0 音效）。

### 4. 字体与名称标识

- 本包未内嵌字体；文档、图表与转播默认使用系统字体（微软雅黑 / Consolas），非 Windows 环境可按需替换为本地字体。
- 《超频核心 / OVERCLOCK CORE》的名称与标识保留所有权利。

## 许可全文

- MIT：见 [`LICENSE`](LICENSE)
- CC0 1.0：https://creativecommons.org/publicdomain/zero/1.0/
