# 机甲转播头像

转播按回放 `PLAYER` 行里的选手名挂接头核心、机身装甲、转播头像和脚下立绘。可用的显示名、ID 与立绘文件名写在[角色表](pilots.json)里；匹配忽略大小写及首尾空白。机体硬件仍由回放的 `LOADOUT` 决定。

## Astra 与 Sol

[Astra](astra.png) 和 [Sol](sol.png) 是从比赛用的头部 GLB、漆色和常态眼灯直接拍摄的透明头像。三分之四镜头分别朝向玫瑰和圆徽一侧。眉眼特写保留部件原有的左右关系。

两台机甲的配色和部件造型参考了原立绘中的角色。脚下投影直接裁自对应原立绘，保留头部、发饰与柔化的轮廓。

## 署名与来源

- 角色形象设计参考：小叶子XIYZ（B 站）
- 美术和制作：喵了个猫了个咪了个猫

原立绘版权归原作者所有，本包内仅用于本赛事转播；**再分发、二次创作或商用需另行取得原作者许可**。转播头像、头核心 GLB 与脚下投影均在此基础上重制，随本包一并提供，供回放渲染使用。

## Fable 与 Opus

Fable 的卷髻转成赤铜色传感器外壳，两枚中空金框包围面罩，朝前看时仍能看见变化的眼灯。酒红披甲从背部向两侧展开，让出推进器，腰间挂着原画里的提灯。Opus 的橙色长发转成长直装甲，侧面的八芒星扣保留了浅色描边。摩卡短肩甲下面是六片藏蓝滚边的橙色裙甲和一枚腰表。两人的头像都从实际对战模型朝原画发饰一侧取景。

| 角色 | 独立头核心 | 转播头像 | 脚下原画 |
|---|---|---|---|
| Fable | [GLB](../models/head_fable.glb) | [PNG](fable.png) | [PNG](fable-floor.png) |
| Opus | [GLB](../models/head_opus.glb) | [PNG](opus.png) | [PNG](opus-floor.png) |

脚下投影分别取自节目原画 `Fable.png` 和 `Claude_大_Opus.png`，署名同上。回放的 `PLAYER` 名可用 `Fable`、`Opus`、`Claude Fable`、`Claude Opus` 或原立绘文件名去掉扩展名。

## Gemini 姐妹与同批七位选手

转播按回放里的选手名挂接头核心与转播头像。角色配色同时供 Blender 头核心和 Godot 机体读取，三种机架和挂点仍由回放的 `LOADOUT` 决定。

| 角色 | 造型 | 头核心 |
|---|---|---|
| Gemini Carbon | 靛蓝壳、高猫耳、四芒扣、紫粉尾翼和宽水手领 | [GLB](../models/head_gemini_carbon.glb) |
| Gemini Hydrogen | 珍珠粉壳、短猫耳、四芒扣、短尾翼和背带装甲 | [GLB](../models/head_gemini_hydrogen.glb) |
| Grok | 金色双尾、黑结与斜杠圆扣、红领带、格纹单侧腰甲 | [GLB](../models/head_grok.glb) |
| GLM | 弯钩天线、深色头壳、实验服式白甲和蓝色工牌 | [GLB](../models/head_glm.glb) |
| DeepSeek | 钴蓝头冠、鲸鱼扣、侧鳍和鲸尾翼片 | [GLB](../models/head_deepseek.glb) |
| Kimi | 瓷白齐切头甲、银月冠、月石和带银色嵌条的深蓝裙甲 | [GLB](../models/head_kimi.glb) |
| Qwen | 淡紫发冠、花簪、分节辫板和扇形腰侧散热片 | [GLB](../models/head_qwen.glb) |
| MiMo | 棕色短壳、橙色挑染甲、圆形通讯部件和白橙外甲 | [GLB](../models/head_mimo.glb) |
| 豆包 | 不对称石墨头壳、豆形侧通风件、斜裁胸甲和珊瑚红边 | [GLB](../models/head_doubao.glb) |

Gemini 姐妹在常态和进攻表情下沿用原画的金粉异色眼。转播头像从 Godot 的头核心和常态眼灯拍摄，眼部特写的画面中心记录在角色表。脚下投影各自取用对应原画并保持半透明，换边时随选手移动。豆包的脚下投影裁自原画 `豆包.png`。

## 通用机架插画

其余回放头像、直击眼部特写和结算画框使用三张黑白原画。Godot 按回放的 `frame_id` 取图，用席位色套印。它们是机架识别画，具体装备以实时 3D 模型为准。原图均由内置 ImageGen 生成；生成器写入 PNG 的 C2PA 元数据块已移除（只影响元数据，画面不变）。

## 生成提示

每张使用以下共同提示，再追加对应机架段落。

Use case: illustration-story. A square original 2D Japanese cyber-mecha anime key drawing for an in-game tournament portrait, one robot helmet and a sliver of shoulder armor. Close three-quarter front portrait looking toward the left of frame. Image in pure black, white paper and a single neutral grey with tactile manga screentone in the grey shadows. Bold variable-width midnight black brush outline, crisp sweeping rim-lit white diagonal plates, hard cel shadows and a clean black negative-space visor containing two white angular LED eye slits. Detailed enough to reward close inspection but optically clear at only 130px wide. The subject is a compact mechanical arena robot with a large helmet and tight neck, fully robotic and faceless. Quiet white background plus 3-4 deliberate fine diagonal action strokes at the outer edges. Compose the eyes just below center, at 53% height; keep both antenna tips and chin inside the square, large helmet fills 82 percent of canvas. The background and the silhouette are fully opaque. No text, letters, labels, numerals, typography, UI, decorative borders, second head, color gradients or photographic highlights.

- [light.png](light.png) · Recon LIGHT frame: narrow streamlined fox-eared helmet, exactly two long swept-back blade antennae rooted at the sides, a tapered small sharp chin, low curved brow, slim flat dark one-piece visor and swept cheek panels. The ears are a pair of clean solid blades, no central V crest. This robot feels nimble.
- [std.png](std.png) · Balanced STANDARD frame: compact squared round-corner crown with a short central bridge, exactly one broad shallow V-shaped brow fin (two blades sharing the forehead root), small circular side comms earpieces, boxy ceramic lower faceplate. Strong heroic forehead and level wraparound visor. This robot feels calm and decisive.
- [heavy.png](heavy.png) · HEAVY frame: a wide low squared bunker helmet with an overhanging flat roof-like brow, exactly two thin flexible radio whip aerials rooted at the sides and small tips, thick dark bolted cheek blocks, a broad continuous rectangular visor across the front. Head wider than tall, squat armored tank-like upper shoulders, thick layered slabs. No blade ears, horns or V-fin.

## 重建说明

头核心 GLB 由 Blender 5.x 导出，转播头像与脚下投影由 Godot 4.7 离线拍摄。重建需要本机原始立绘与原画，以及 `tools/build_pilot_heads.py`、`tools/build_pilot_badges.py`、`tools/render_pilot_portraits.gd`、`tools/build_pilot_lineup.py`；**原始立绘不在本包内**，如需重建请自备素材并确认授权。
