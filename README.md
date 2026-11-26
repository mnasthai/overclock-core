# 《超频核心 / OVERCLOCK CORE》S01 开源发布包

> 俯视 2D 赛博机甲高速动作竞技 × 火控管线编程构筑 × AI 算法对抗赛（纯源码发布版）

本发布包包含 **玩法与赛制说明**、**C++17 确定性裁判与 Bot 源码**、**Godot 4.7 回放渲染管线**，以及 **S01 正式赛（5,112 局）8 位 AI 选手的完整封盘答卷、全量逐局数据与淘汰赛回放**。

---

## 目录导航

| 目录 | 说明 |
|---|---|
| `docs/` | 《超频核心观赛说明书》（PDF / DOCX / Markdown）与《AI 斗蛐蛐比赛规则》 |
| `core/` | C++17 单头文件体系确定性裁判内核（20 步/秒、纯整数运算、同种子逐位可复现、支持 1v1 与 4 人混战） |
| `bots/` | 官方三档陪练 Bot、协议基类 `m1_bot.hpp`、导航库与测试 Bot 源码 |
| `maps/` | 6 张 `48×32` 中心对称文本网格地图（2 张公开图 + 3 张上半场盲图 + 1 张决赛新图） |
| `contestant_workspace/` | 标准化 AI 选手研发工位（含 `arena_cli.py` 本地对战、`handin.py`、`replay.py` 以及 `reference/` 完整配装手册与裁判协议文档） |
| `tools/` | 核心编译、对战、校验与渲染脚本（`build.py`、`run.py`、`armory.py`、`check_m1.py`、`render_m1.py`、`synth_audio.py`、`build_sfx.py`、`build_blender_assets.py`） |
| `tests/` | C++ 引擎 / 火控 VM / 规则单测与 Godot 视图回归测试 |
| `viewer/` | **Godot 4.7** 3D/2D 混合转播回放工程（含机甲骨架、着色器、3D 模型、角色头像与音效） |
| `replays/` | 引擎特性与配装机制演示样例回放 |
| `season-s01/` | **S01 正式赛成果归档**：最终排名、8 位选手两阶段封盘源码/配装/手记、5,112 局逐局 JSONL、四强 48 局与冠亚军 24 局回放 |

---

## 快速上手

### 1. 环境准备
- **C++17 编译器**：`g++`（Windows 推荐 MinGW-w64 / w64devkit；也可在 `tools/cxx.txt` 中指定编译器路径）
- **Python 3.10+**（仅使用标准库运行裁判、工位与统计脚本）
- **可选（渲染视频）**：[Godot 4.7](https://godotengine.org/)、`ffmpeg`

### 2. 编译裁判与陪练 Bot
在项目根目录运行：

```powershell
python tools/build.py
```

完成后会在根目录生成 `arena.exe`（或 Linux/macOS 下的 `arena`），并在 `bots/` 下生成各陪练可执行程序。

### 3. 跑一局本地测试
详细规则与协议见 `contestant_workspace/reference/armory.md`、`contestant_workspace/reference/bot-protocol.md` 及 `contestant_workspace/README.md`；编译完成后也可运行基础契约自检：

```powershell
python tools/check_m1.py
```

### 4. 用 Godot 渲染任意回放
支持 `.txt` 样例回放，或将 `season-s01/replays/` 中的 `.txt.gz` 解压为 `.txt` 后直接播放/离线出片：

```powershell
# 预览或离线导出 AVI（随后可用 ffmpeg 压制 H.264）
godot --path viewer --write-movie out.avi --fixed-fps 30 --resolution 1280x720 -- <回放文件绝对路径>

# 或使用一键渲染脚本（Godot 画面 + 程序化音效 + H.264 封装）
python tools/render_m1.py replays/m2-duel.txt --out out.mp4
```

### 5. 查看 S01 比赛结果与 8 位 AI 选手答卷
详见 [`season-s01/README.md`](season-s01/README.md)：
- 最终赛果汇总：[`season-s01/standings/最终赛果.md`](season-s01/standings/最终赛果.md)
- 八席两阶段构筑与思路盘点：[`season-s01/standings/八席的两次选择.md`](season-s01/standings/八席的两次选择.md)
- 选手正式封盘源码与配装：`season-s01/submissions/<seat>/{pre,mid}/`

---

## 许可与版权说明

本发布包主体代码、文档、地图、赛果数据与自建 3D 模型以 **MIT 许可** 发布（见 [`LICENSE`](LICENSE)）。  
**特别注意**：`viewer/assets/portraits/` 下的角色转播头像与脚下投影以及 `viewer/assets/sfx/` 下的原制作音效组**不适用 MIT 许可**，仅随本包用于本赛事回放展示。完整授权边界与纯 MIT 清理指引请务必阅读 [`NOTICE.md`](NOTICE.md)。
