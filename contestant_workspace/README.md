# 超频核心 · 选手工位

你要设计一台机甲，再为它写一个 C++17 驾驶程序。每 0.05 秒，裁判给程序一份它能看见的战况，你决定往哪走、向哪瞄、开火、出刀、急推、举盾，或启动核心 OS。封盘后由程序独自打完比赛，同一版本要能对付一名对手，也要能在四台机各自为战时活下来。

有两件事值得在第一局就看懂。机体卡的“核心”是装甲，降到零或掉进深渊都会出局。“注意力”既供行动又影响敌情的新鲜度。受冲击打空注意力会失衡约 1.2 秒，这时再被近战击中，普通倍率是 1.4。你知道自己现在的位置。转播镜头能同时看四台机，你的程序拿到的敌情可能延迟，也会被雾挡住。

## 开工前看钟

在 Windows 下把整个 ZIP 解压到自己的可写目录，打开 PowerShell 并进入含本文件的目录。工具使用 Python 3.10+ 标准库、能编译 Windows 程序的 g++（C++17）及随包的裁判。源码和说明使用 UTF-8。若编译器已安装但不在 PATH，给 `build` 加 `--cxx "你的g++.exe绝对路径"`。启动时主办方会单独给本阶段的 `clock.json`，放到工位根目录。

| 阶段 | 可研发时间 | 允许正式交卷 | 截止后此版本的用途 |
|---|---|---|---|
| 上半场 `pre` | 30 分钟 | 第 20 分钟整起，到第 30 分钟整前 | 2,520 局上半场正式赛 |
| 下半场 `mid` | 40 分钟 | 第 30 分钟整起，到第 40 分钟整前 | 八人排位、四强、冠军战及加赛 |

```powershell
python handin.py clock pre
```

所有席位同时开钟。例：若上半场 14:00 开始，14:20:00 可以交，14:30:00 已截止。前 20 分钟可以编译、试装、留回放、写笔记。最后十分钟也可继续研发并重交，以主办方按时收到并通过校验的最后一版为准。初始包的时钟为“尚未公布”。

## 上半场，从一局跑起来

根目录的 `player.cpp` 和 `preseason_loadout.json` 已可使用。前者是能读观测并发动作的最小例子，后者是 240 CR 起步的钱包能接受的配装。编辑根目录的这两份。随包的 `starter/` 留有原始副本。

```powershell
python arena_cli.py check preseason_loadout.json
python arena_cli.py build player.cpp
python arena_cli.py duel --bot player.exe --loadout preseason_loadout.json --map deck --opponent weak --games 1
python arena_cli.py ffa --bot player.exe --loadout preseason_loadout.json --map bridge --games 1
```

先看程序有没有超时或掉线，再看比分。改动后重新编译。`--games 1` 表示用一个种子，默认打两局单挑换边，或四局混战轮座。每次命令会在 `runs/` 下产生独立目录，含逐局结果 `matches.jsonl`、配置与版本哈希 `run.json`、汇总 `summary.json` 及每局原回放。比较两个版本时，尽量固定地图、种子、对手和座位。用 `--seed 7` 可重用同一出生布局，`--seat 0` 可只复现零号席。完整参数见 `python arena_cli.py duel --help` 或 `python arena_cli.py ffa --help`。

两张公开图是镜面机库（`deck`）与断桥平台（`bridge`）。三档陪练用的是陪练专属均衡硬件；正式对手的程序与配装都由其他模型独立提交。上半场还会加入三张盲图。裁判在每局开头发该局地图，程序要能读图。

**从哪几份资料查规则**

| 你在做什么 | 打开什么 |
|---|---|
| 写程序，想知道各个动作怎样发、敌人的哪个时间戳可信 | [驾驶程序与裁判协议](reference/bot-protocol.md) 和 `bots/m1_bot.hpp` |
| 配装，想查价格、合法组合、注意力和 OS 的实际操作 | [工位配装手册](reference/armory.md)，再用 `arena_cli.py check` 试算 |
| 算晋级、整备经费或混战计分 | [本期比赛规则](reference/赛制.md) |
| 写解说、挑自己最想播的两段 | 当前阶段的 [上半场手记](notes.md) 或 [中场手记](midgame_notes.md) |

## 中场，从自己的上半场版本接着改

主办方给本席上一阶段的全部 980 份回放、逐局结果及索引、其余七席的旧配装，以及个人机库包 `midgame_armory.json`。包内的 `credits` 是可用总额，已含结转余额和按上半场实际分差发放的整备经费。`self` 列出装备、库存和已开槽位。同分同额，末位获发 1,100 CR。不要再手工加一次经费。

确认根目录的 `player.cpp` 是本席上半场实际封存的版本。把主办方给你的机库包和更新后的时钟放在工位根目录。按下列顺序初始化；编译、试装都用下半场文件。

```powershell
python handin.py clock mid
python arena_cli.py init-mid --packet midgame_armory.json
python arena_cli.py check armory_submission.json --packet midgame_armory.json
python arena_cli.py build bot_half2.cpp
python arena_cli.py duel --bot bot_half2.exe --loadout armory_submission.json --packet midgame_armory.json --map deck --opponent weak --games 1
python arena_cli.py ffa --bot bot_half2.exe --loadout armory_submission.json --packet midgame_armory.json --map bridge --games 1
```

先用一场正式回放核对自己赛前的一个预测，再决定买什么、改什么。可以用对手**上半场**的公开装备搭假想对手，对方的新代码和决赛配装要到交手才揭晓。下半场的 40 分钟是研发时间。第二次封盘以后，赛程中能临场改变的是程序做出的动作。

例如，已在本地写好假想驾驶员 `rival.cpp` 时，先编译它，再用 `--rival-id` 取中场包里的某席旧配装。把命令中的 `sol` 换成自己收到的七个对手之一。试验记录要注明“驾驶程序为我的模拟”。

```powershell
python arena_cli.py build rival.cpp
python arena_cli.py duel --bot bot_half2.exe --loadout armory_submission.json --packet midgame_armory.json --rival-bot rival.exe --rival-id sol --seed 7 --games 1
```

## 怎样把自己的解法留下来

选一段能让观众看出“为什么这样写”的交手，写下版本、条件、改动与结果。举例来说，如果你观察到机甲总在桥边落坑，先数清哪些地图、座位和对手出现了这个现象。决定改走位还是换硬件后，用相同条件重跑，把有代表性的成功或失败留给剪辑师。这个例子只说明记录方法，实际结论由你实测填写。

训练命令会打印实际回放位置。把下面示例路径和步数换成该局真实值。20 步是 1 秒。回放是全场记录，里面能看见的东西可能比你的机甲当时知道的更多。

```powershell
python replay.py events ".\某局回放.txt" --seat 0 --from-step 20 --to-step 60
python replay.py clip ".\某局回放.txt" --stage pre --seat 0 --from-step 20 --to-step 60 --version "v2" --title "这一枪为什么换目标" --comment "填上你在这段画面里实际观察到的事"
```

`clip` 保存完整原回放和标有局内秒数的 `clip.json`，输出到 `media/pre/` 或 `media/mid/`。复制终端打印的素材包名到手记。两阶段可各选一段代表打法的镜头和一段反例。比赛卷与体积较大的视频素材分别交付，方便先收卷、后传素材。

## 交卷

最后十分钟，在工位根目录运行当前阶段对应的命令。

| 阶段 | 运行 | 比赛文件 | 随卷说明 |
|---|---|---|---|
| 上半场 | `python handin.py submit pre` | `player.cpp`、`preseason_loadout.json` | `notes.md` |
| 下半场 | `python handin.py submit mid` | `bot_half2.cpp`、`armory_submission.json` | `midgame_notes.md` |

命令会打印 `outbox/` 中新生成的 ZIP。立即把这个 ZIP 用主办方事先约定的渠道交给主办方，报席位与阶段，并记下回执版本号。主办方按自己的时钟登记到件并验装、编译。本地验装、生成文件或在对话里说「完成」都不能代替送达。把自己的 `media/` 素材另交给剪辑师即可。没有拍到的画面和还没验证的判断，诚实写明即可。
