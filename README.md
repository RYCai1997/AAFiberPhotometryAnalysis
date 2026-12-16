# AAFiberPhotometryAnalysis

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](CMakeLists.txt)
[![Qt6](https://img.shields.io/badge/Qt-6-41CD52.svg)](CMakeLists.txt)

> **中英双语文档 / Bilingual Documentation**: [中文说明](#中文说明) | [English Documentation](#english-documentation) | [参考文献 / References](#参考文献--references) | [作者与致谢 / Authors & Acknowledgements](#作者与致谢--authors--acknowledgements)

---

## 中文说明

**AAFiberPhotometryAnalysis v1.1** 是一款基于 **C++20 / Qt6** 开发的原生桌面端光纤记录（Fiber Photometry）分析软件，覆盖从**单记录预处理（Single Recording Analysis）**到**多动物/多通道批量事件对齐与出版级作图（Fiber Trace Batch）**的完整工作流<sup>[1, 6]</sup>。本软件以 **GNU GPL v3.0** 协议开源。

> **v1.1 说明**：本版基于上游 v1.0.0 新增了 **`5. Spontaneous Events`（自发事件分析）** 页面（滑动 baseline n×SD 自发事件检测、刺激 Marker 屏蔽、trace 拖选分析窗、470/410/ratio 三路单事件预览与 peri-event 平均）以及 **`3. Events` 事件基线可选用 `2. Trace` 基线窗** 的选项；差异细节见文末「v1.1 改动（相对 v1.0.0）」。

### 0. 快速下载与安装（Windows 10 / 11 64-bit，免配置开箱即用）
前往本仓库的 [**GitHub Releases**](https://github.com/RYCai1997/AAFiberPhotometryAnalysis/releases) 页面下载最新版本（无需安装 Python、Qt 或 MSYS2）：
- **安装版（推荐）**：下载 `AAFiberPhotometryAnalysis-v1.0.0-Setup-win64.exe`，双击按向导安装，自动创建开始菜单与桌面快捷方式（支持标准用户免管理员权限安装与系统自带卸载）。
- **绿色便携版**：下载 `AAFiberPhotometryAnalysis-v1.0.0-Portable-win64.zip`，解压后双击根目录 `AAFiberPhotometryAnalysis.bat`（或 `bin\AAFiberPhotometryAnalysis.exe`）即可运行。

### 1. 核心特性
- **原生直接读取，不修改原始数据**：自动识别 RWD（CSV）与 Inper（SQLite `data.db`）格式，所有分析缓存与导出文件均隔离保存在 `<原始文件夹>/<原始文件夹名>-Analysis/` 内。
- **独立数据质控页（`3. Data QC`）**：位于光漂白拟合之前，支持**伪影区间删除与自动拼接**（未被覆盖的 Marker 随数据点自动前移，被删除区间覆盖的 Marker 自动定位至拼接点）及**信号台阶跳动矫正**（减法对齐前后基线中位数，可选延续至记录末尾）。
- **严谨的三步预处理工作流**：`Offset / F0 & 光漂白矫正`<sup>[1–3, 6]</sup> → `有效区间裁切与时间归零（保持拟合与运动矫正参数不变）` → `运动伪影矫正（Regression / Ratio）`<sup>[1, 2, 4, 5, 8–10]</sup>。
- **已分析数据一键回溯、查看与再编辑**：打开文件夹时自动识别并导入已有 `analysis_params.json`（v1.1 完整快照）或 `.aafpa` 缓存；同时提供 **`Load Saved Analysis...`** 按钮随时切换、修改并重新保存任意已导出通道的分析结果。
- **事件对齐后处理与交互优化**：支持在计算完事件 `dF/F0` 与 `Z-score` 后进行平滑（Smooth）与降采样（Downsample）并同步传递至导出文件；右侧所有预览图统一支持横轴时间单位切换（`Auto / s / min / h`，自动按 `≤ 120` 阈值择优）、高速缓存无卡顿悬浮十字光标，以及 Export 页的 `Full Trace + Event Average` 联合预览。
- **多通道 & 分波长批量分析与出版级作图**：支持按动物、通道（`CH1`/`CH2`）、事件名（自动识别）和荧光波长（`MotionCorrected` / `470` / `410` / `560`）灵活筛选与分组统计（`dF/F0`、`Z-score` 与梯形积分 `AUC`）<sup>[1, 7, 8]</sup>；白底纯黑轴、默认 `30 pt` 字体、固定比例预览与矢量 `plot.svg` + 高分 `plot.png` 导出。
- **自发事件分析（`5. Spontaneous Events`）**：针对非刺激锁定的自发瞬变，支持 `470 dF/F0`、`410 dF/F0` 或 `Ratio 470/410 dF/F0` 信号（470/ratio 默认向上、410 默认向下）；以滑动局部 baseline/SD（默认 30 s，稳健 `median + 1.4826·MAD` 或 `mean + SD`）做 `n × SD` 阈值检测与事件分割；自动按记录中已有的 Marker 屏蔽 `[marker − 5 s, marker + 30 s]`（可改，屏蔽窗不计入 baseline/SD、重叠事件被剔除并计数）；可在 trace 上拖选分析窗（如 0–30 min）；同一事件在 470/410/ratio 三路信号上的 ±15 s 预览与三路 peri-event 平均（mean ± SEM）同屏给出；导出事件表、四分位分箱表、peri-event 矩阵、三路平均表、单事件预览表及 PNG/SVG 图件。
- **事件基线可选 Trace 窗（`3. Events`）**：`Use 2. Trace baseline window instead` 勾选后，每个 Trial 的 F0 与 z-score 基线统计改用 `2. Trace` 中设定的 baseline 范围（如整段 0–20 min），而非刺激前 X 秒；取消勾选则保持原行为。

---

### 2. 完整工作流与工作方式

#### 阶段一：单记录分析（Single Recording Analysis）

1. **`1. Data Input`（数据导入）**
   - 选择包含单只动物原始记录数据的文件夹，程序自动识别数据来源：
     - 若 `<文件夹>/<文件夹名>-Analysis/AAFiberPhotometry_session.aafpa` 已存在，自动恢复上一次的参数、Marker 编辑及拟合缓存；
     - 否则自动读取 **RWD CSV** 或 **Inper SQLite (`data.db`)**。
   - 预览区支持鼠标滚轮缩放与拖拽查看全记录信号。

2. **`2. Marker Check`（事件标记核对与编辑）**
   - 自动读取 RWD `Events.csv` 或 Inper 数据库中的 TTL Marker（含持续时间 `duration`）。
   - 支持多种添加/编辑方式：
     - 手动输入时间与 duration 添加单个 Marker，或按 `Shift + 左键点击` 在曲线上点选添加；
     - 批量生成等间隔 Marker 序列（指定起始时间、间隔、duration 与个数）或从 CSV 批量导入；
     - 在表格或图上单选/多选（`点击`、`Ctrl+点击`、`Alt+框选`）后**右键**批量修改名称、duration、时间偏移或删除；
     - 内置 **`InjectionFinder`** 工具：基于中位数绝对偏差（MAD）稳健异常检测<sup>[11]</sup>，直接对内存中的 RWD/Inper 信号自动检测注射伪影窗口并一键转为 Marker。

3. **`3. Data QC`（数据质控：伪影切除与信号跳动矫正）**
   - 在光漂白拟合前对原始记录进行非破坏性预处理（不修改原始文件）：
     - **Artifact Removal（伪影区间删除与拼接）**：删除指定异常区间并无缝拼接后续数据；未被删除覆盖的 Marker 自动随数据点前移保留，被删除区间覆盖的 Marker 自动定位到对应拼接点。
     - **Signal Jump Correction（信号跳动矫正）**：在拼接后时间轴上指定跳动前基线窗口与跳动后窗口，计算中位数差值做减法对齐（可选将偏移延续至记录末尾），支持全通道或指定通道/波长。

4. **`4. Single Trace Analysis`（单条曲线分析与导出）**
   - 顶部提供 **`Load Saved Analysis...`**（回溯导入已保存的 `analysis_params.json` 进行查看、修改与再保存）与 **`Reset Trace to Raw`** 回退键。
   - **Tab 1 — `1. Fit`（严格按 3 步顺序执行）**：
     1. **Channel, Offset, F0 & Bleaching Correction**：选择通道（如 `CH1`、`CH2`），点击 `Auto-Search Offset & F0` 利用滑动窗口中位数与 MAD 稳健统计<sup>[11]</sup>全局搜索最低稳定暗底值 `Offset` 及下降前稳定平台 `F0`（图上实时显示水平参考线）；配置光漂白拟合模型——支持双指数/单指数衰减与线性模型（采用 Levenberg–Marquardt 结合 Soft-L1 鲁棒损失优化<sup>[1, 6, 9, 10]</sup>），或非参数自适应迭代重加权惩罚最小二乘 **`Penalized airPLS`**<sup>[2, 3]</sup>，支持加法（`F - fit + F0`）与乘法（`F / fit * F0`）矫正形式——点击 **`Apply Bleaching Correction`** 后右侧刷新漂白矫正后的 470/410 曲线。
     2. **Valid Data Range**：设定有效分析时间段并点击 **`Apply Valid Range (Crop & Zero Time)`**，仅裁切并将时间轴从 `0` 重新计时（例如 `41–61 min` 重映射为 `0–20 min`），不重置已有光漂白拟合与运动矫正参数。
     3. **Motion Correction**：利用等吸收点（isosbestic，如 410 nm）参考通道<sup>[1, 4, 5]</sup>选择分析信号、参考信号及矫正方式——**`Regression`**（基于 Soft-L1 鲁棒回归将参考通道映射至信号通道并扣除运动伪影<sup>[1, 2, 4, 8, 10]</sup>）或 **`Ratio`**（双波长比值归一化<sup>[1, 5]</sup>），点击 **`Apply Motion Correction`** 生成 `MotionCorrected` 信号。
   - **Tab 2 — `2. Trace`**：查看原始/拟合/矫正曲线，配置平滑、降采样及全记录 `dF/F0`、`Z-score` 基线<sup>[1, 7]</sup>。
   - **Tab 3 — `3. Events`**：默认同时选中 `MotionCorrected` 与各原始波长（`470` / `410` 等），按选定 Marker 与事件前基线窗对齐计算每个 Trial 的 `dF/F0` 与 `Z-score`（支持单 Trial SD 与 Pooled Baseline SD）<sup>[1, 7, 8]</sup>；**基线可选**：默认取每个 Trial 刺激前 `Baseline` 秒，勾选 `Use 2. Trace baseline window instead` 后改用 `2. Trace` 中设定的 baseline 范围（手动起止，或 pre-marker 模式下当前选中 Marker 往前 X 秒）作为 F0 与 z-score 的基线，此时刺激前秒数输入框变灰、下方实时显示生效窗口（例如 `Trace baseline: 0.000 - 20.000 min (from 2. Trace); the pre-stimulus seconds above are ignored.`）；支持在计算完成后应用 **Post Smooth** 与 **Downsample**（以 `t = 0` 为锚点并传递至后续导出）；伪彩热图支持切换色阶（`Blue-Green-Yellow`、`Jet`、`RdBu_r`、`Parula`、`Plasma`）、手动色标范围（Min/Max）及与曲线联动的时间轴缩放。
   - **注意**：若所选 Trace 基线窗包含刺激响应段，基线 SD 会被抬高、z-score 幅度会被压小；想让 z 保持「相对安静基线」的语义，请把 Trace 基线设在无刺激的一段。pre-marker 模式下事件基线取当前选中 Marker 往前 X 秒的单一窗口，更推荐用 manual 模式显式给出起止。
   - **Tab 4 — `4. Export`**：
     - 右侧实时预览 **Full Trace** 与 **Event Average** 叠图；
     - 输出目录名自动固定为 `output_<动物编号>_<通道>_<荧光波长>`（位于 `<动物目录>/<动物目录>-Analysis/` 下）；
     - 默认勾选 Batch 分析所需的 **Event dF/F0 CSV** 与 **Event Z-score CSV**（取消勾选时弹窗提示），其他全记录/图件均为可选并自动记忆上次选择；
     - 每次导出均自动写入完整版 **`analysis_params.json`**（Schema 1.1，完整记录 QC、Marker、光漂白拟合参数、Valid Range、全记录与事件参数），支持日后一键回溯与再编辑。

---

#### 阶段二：自发事件分析（`5. Spontaneous Events`）

1. **信号与预处理**：在 `1. Data Input` 载入记录后进入 `5. Spontaneous Events`，页面复用会话的预处理结果（与 `4. Single Trace` 相同的漂白/运动矫正参数；若会话无保存配置则使用本页 `Preprocessing` 的 `Analysis nm` / `Reference nm` / `Combine`）。可选 Channel 与 Signal：`470 dF/F0`、`410 dF/F0`、`Ratio 470/410 dF/F0`（ratio 由两路 corrected trace 相除并做近零保护后，按同一 baseline 窗计算 dF/F0）；切换 Signal 时 Direction 自动取默认方向（470 向上、410 向下、ratio 向上），之后可手动修改。
2. **检测参数**：`Threshold (× SD)`（默认 3.0）、`Baseline window`（默认 30 s）、`Baseline statistic`（`Robust (median + MAD)` 或 `Mean + SD`）、`Smoothing`（默认 0.20 s）、`Min inter-event`、`Max event width`、`Min amplitude`、`Direction`。检测使用滑动局部 baseline/SD（粗网格抽样后线性插值），事件按「上穿 n×SD 进入、回落至 35 % 阈值以下离开」分割。
3. **刺激 Marker 屏蔽**：`Stimulus markers` 分组默认勾选 `Ignore windows around markers`，对记录中每个 Marker 屏蔽 `[marker − Before, marker + After]`（默认 5 s / 30 s，可改）；屏蔽窗内样本不参与 baseline/SD 估计，与屏蔽窗有重叠的候选事件全部剔除并计入 `n_rejected_marker`，trace 上以灰色竖带标出屏蔽窗，头部统计与 summary 中显示 `Stimulus masking: … window(s) from … marker(s) | … event(s) suppressed`。
4. **分析窗口**：`Analysis window` 的 Start/End（min）可直接输入，或勾选 `Select range by dragging on the trace` 后在 trace 上用鼠标横向拖出区间（松手即自动重算）；`Full recording` 恢复全段。拖选模式下在区间内部再次拖动会创建新的窗口，靠近两端则调整边界。
5. **事件窗口与对齐**：`Peri-event window` 设 `Pre` / `Post` / `Trial baseline`（s）与 `Align to`（`Onset` / `Peak`），得到每个事件在 `[-Pre, +Post]` 上的 trial 矩阵及 mean / SEM / median。贴边被截断的事件不纳入统计。
6. **单事件三路预览**：`Single event preview` 面板选择 `Event #`（`<` / `>` 逐个翻页）与 `Half window (±)`（默认 15 s），同一事件在 470 / 410 / ratio 三路信号上以相同时间锚点对齐显示（默认 −15…+15 s，0 处有 onset/peak 虚线）。勾选 `Show only these three preview panels` 只显示 3 张预览 + 3 张三路 peri-event 平均图，便于逐事件翻看。
7. **三路 peri-event 平均**：同一组事件时刻（onset 或 peak）分别在三路信号上取值（线性插值）、各自做 `[-Trial baseline, 0)` 的 per-trial 基线扣除后，输出各自的 `mean ± SEM`，得到三张 `Peri-event mean — <信号> (n = …, aligned to onset/peak)` 面板，可直接比较同一批事件在 470/410/ratio 上的平均形态。
8. **结果统计与导出**：
   - 头部统计：事件数、速率（/min）、幅度 mean/median/SD、宽度与 FWHM、IEI mean/median/CV、活跃比例，以及 `Rejected`（duration / refractory / amplitude / window edge / stimulus window）计数；`Amplitude / interval split` 表按幅度四分位与 IEI 四分位分别给出事件数、平均幅度、宽度、FWHM、IEI。
   - 点击 `Export results...` 并选择输出目录后生成 `spontaneous_<Channel>_<Source>/`（如 `spontaneous_CH1_470/`）：
     - `…_spontaneous_events.csv`（逐事件：index、onset/peak/offset（min 与 s）、peak_percent、amplitude_percent、amplitude_zs、width_s、fwhm_s、rise_s、decay_s、auc_percent_s、baseline、local_sd、threshold 等）
     - `…_spontaneous_peri_event.csv`（trials 矩阵及 mean/SEM/median，相对事件零点的时间轴）
     - `…_spontaneous_bins.csv`（幅度四分位箱、间隔四分位箱统计）
     - `…_peri_event_means.csv`（三路 470/410/ratio 的平均曲线与 SEM：`time_s,470_mean,470_sem,410_mean,410_sem,ratio_mean,ratio_sem`）
     - `…_event_preview.csv`（当前所选单事件的三路预览：`time_s,470_dff_percent,410_dff_percent,ratio_dff_percent`）
     - `…_spontaneous_summary.txt`（参数、统计、屏蔽与剔除信息）
     - `…_events.png` / `…_events.svg`（当前布局的完整图件）。

---

#### 阶段三：批量事件统计与出版级作图（`6. Fiber Trace Batch`）

1. **双栏选文件**：右侧浏览实验目录，选中实验组文件夹、单只动物文件夹或通道文件夹后点击 `<- Add` / `<- Scan Folder` 加入左侧队列（自动展开多通道目录，自动忽略全记录 Trace 文件，仅读取 Event Trial 数据）。
2. **自动识别与筛选**：
   - 自动从 `analysis_params.json`、目录名与 CSV 文件名识别可用通道（`Channel (Auto)`）和事件名（`Event (Auto)`）；
   - 可在 `Z-score (Event Trials)` 与 `dF/F0 (%) (Event Trials)` 之间随时无缝切换；
   - 可按 `Trace / Wavelength` 选择 `Auto (MotionCorrected first)`、`MotionCorrected`、`470 nm`、`410 nm` 或 `560 nm`。
3. **预览与样式微调（不自动写盘）**：
   - 点击 **`Preview Batch Plot`** 在内存中计算群体 Mean/SD/SEM 与每只动物/通道在设定时间窗内的带符号梯形积分 **AUC**（单位：`Z-score·s` 或 `% dF/F0·s`，按时间步长加权积分）<sup>[1, 7, 8]</sup>，并刷新右侧固定比例白底预览图与 `Metrics` 表；
   - 右侧预览区固定画布比例不随窗口拉伸，按住 **`Ctrl + 滚轮`** 可缩放视图（右上角实时显示 `Zoom: XX%`），取消了普通滚轮移轴与图内数据缩放；
   - 可自定义图像比例（`4:3` / `1:1` / `16:9` / `3:2` / 自定义 `W x H`）、单动物与平均线宽、坐标轴线宽、Tick 长度、Tick 数字与轴距离、轴标题与轴距离、各文本元素独立字体与字号（默认 `30 pt`）、以及事件标记（**虚线**位于数据曲线上方，可调线宽/虚线长/间隔/颜色；**Shadow** 位于数据曲线下方，可调事件时长/透明度/颜色）。
4. **手动保存（`Save Batch`）**：
   - 预览确认无误后点击 **`Save Batch`**，程序在选定 `Output Folder` 下自动新建命名规范的子文件夹并输出 **`plot.svg`**、**`plot.png`**（2× 高分辨率白底图）、**`metrics.csv`**、**`aligned_summary.csv`** 与 **`analysis_parameters.txt`**。

---

### 3. 输入格式与文件夹命名规范

#### 3.1 原始数据格式要求
| 数据系统 | 必需文件 | 关键列 / 表结构要求 |
| :--- | :--- | :--- |
| **RWD** | `Fluorescence.csv`（必需）<br>`Events.csv`（可选） | 第 1 行为元数据行，第 2 行为表头；包含 `TimeStamp` 及 `CH<n>-410` / `CH<n>-470` / `CH<n>-560` 列（支持 UTF-8 / GB18030）。 |
| **Inper** | `data.db`（SQLite3） | 原生双 Schema 直接内存读取，自动提取多通道 410/470/560 荧光序列及 `Input` TTL 脉冲时间戳与持续时长。 |

#### 3.2 推荐目录层级与自动命名规则
```text
<ExperimentGroup>/                           # 例如: D:/AgentStudy/Footshock/BLA/A_Dagla-cKO/
├── <SessionFolder>/                         # 例如: 20241020_DaglaKO_0.5mA_footshock/
│   ├── <AnimalID>/                          # 例如: C56/（目录名即作为动物编号 AnimalID）
│   │   ├── data.db  (或 Fluorescence.csv)   # 原始数据（程序绝不修改）
│   │   └── <AnimalID>-Analysis/             # 自动创建的单记录分析目录，例如: C56-Analysis/
│   │       ├── AAFiberPhotometry_session.aafpa        # 自动保存的二进制会话与拟合缓存
│   │       ├── output_<AnimalID>_<Channel>_<WL>/      # 固定命名，例如: output_C56_CH1_470/
│   │       │   ├── analysis_params.json               # 自动导出的分析参数与元数据文件
│   │       │   ├── event_trials_<Event>_dFF0.csv      # Batch 输入：dF/F0 各 Trial 数据
│   │       │   ├── event_trials_<Event>_zscore.csv    # Batch 输入：Z-score 各 Trial 数据
│   │       │   └── (可选导出图件 PNG / SVG / CSV)
│   │       ├── output_<AnimalID>_<Channel2>_<WL>/     # 多通道独立存放，例如: output_C56_CH2_470/
│   │       └── spontaneous_<Channel>_<Source>/        # 自发事件导出（Export results... 所选输出目录下，默认此处），例如: spontaneous_CH1_470/
│   │           ├── spontaneous_<Channel>_<Source>_spontaneous_events.csv
│   │           ├── spontaneous_<Channel>_<Source>_spontaneous_peri_event.csv
│   │           ├── spontaneous_<Channel>_<Source>_spontaneous_bins.csv
│   │           ├── spontaneous_<Channel>_<Source>_peri_event_means.csv
│   │           ├── spontaneous_<Channel>_<Source>_event_preview.csv
│   │           ├── spontaneous_<Channel>_<Source>_spontaneous_summary.txt
│   │           └── spontaneous_<Channel>_<Source>_events.png / .svg
│   └── ...
└── <Parent>_<Metric>_<Event>_<Channel>_<Wavelength>/  # Save Batch 自动新建的输出子文件夹
    │   # 例如: A_Dagla-cKO_dFF0_shock_CH2_MotionCorrected_470nm/
    ├── plot.svg                             # 矢量出版图（白底纯黑轴）
    ├── plot.png                             # 高分辨率 2× 位图（白底纯黑轴）
    ├── metrics.csv                          # 各动物/通道的 Trial 数、AUC、窗口均值
    ├── aligned_summary.csv                  # 群体时间轴与 Mean / SD / SEM / N
    └── analysis_parameters.txt              # 本次 Batch 统计参数记录
```

> **Event Trial CSV 列格式要求**：首列为 `Time_s`（相对事件零点的秒数），数据列带信号前缀 `MotionCorrected_`、`470_`、`410_`、`560_`（如 `MotionCorrected_dF/F0_trial01`、`470_Z-score_trial01`；同时向下兼容无前缀历史文件 `dF/F0_trial01` / `Z-score_trial01`）。

---

### 4. 从源码编译（Windows / MSYS2 UCRT64）
需要工具链：`C++20` 编译器（GCC/MinGW64）、`CMake >= 3.22`、`Ninja`、`Qt6 (Core, Gui, Widgets, Svg, Concurrent)`、`Eigen3`、`nlohmann_json`、`SQLite3`。推荐的 MSYS2 UCRT64 包：

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-qt6-base \
  mingw-w64-ucrt-x86_64-qt6-svg mingw-w64-ucrt-x86_64-eigen3 \
  mingw-w64-ucrt-x86_64-nlohmann-json mingw-w64-ucrt-x86_64-sqlite3
```

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 8
# 运行 112 项核心单元测试（离屏模式）
$env:QT_QPA_PLATFORM = "offscreen"
.\build\test_aafpa_core.exe
```

> v1.1 含 **145** 项核心单元测试（原 112 项 + 自发事件检测/分箱/三路平均/预览/事件基线模式等新增断言）。运行时需要 Qt6 运行库；绿色版用 `windeployqt6 --release --no-translations --no-system-d3d-compiler --no-opengl-sw bin\AAFiberPhotometryAnalysis.exe` 把 Qt6 DLL 与插件部署到 `bin\`。

#### v1.1 改动（相对 v1.0.0）

- **新增页面 `5. Spontaneous Events`**（原 `5. Fiber Trace Batch` 顺延为 `6.`）：
  - 核心实现：`src/core/spont_events.{hpp,cpp}`（`SpontSignal`/`SpontEventConfig`/`SpontEventResult`/`SpontPeriCurve`、`build_spont_signal`、`detect_spontaneous_events`、`average_peri_events`、`extract_event_preview`、`write_spont_outputs`）；
  - 页面实现：`src/ui/page_spont_events.{hpp,cpp}`；`src/ui/main_window.{hpp,cpp}` 注册导航与 session 广播；`src/plotting/sci_plot_widget.{hpp,cpp}` 增加拖选创建区间模式（`setRegionCreateEnabled`）；
  - 信号：470/410 复用 `RwdNormalizedData::dff_by_wl`，ratio 由 `corrected_traces` 相除（`|ref| ≤ max(1e-12, 0.02 × median(|ref|))` 处置 NaN）后按同一 baseline 窗计算 dF/F0；当前只输出 dF/F0 %，不提供 ratio 的全局 z（全局 z 只存在于 `zscore_trace.csv` 的 analysis trace 与各波长列）；
  - 检测：滑动局部 baseline/SD（默认 30 s，`median + 1.4826·MAD` 或 `mean + SD`，粗网格 ~0.5 s 抽样后线性插值）→ `z = ±(y − local_baseline)`、`thr = n×SD`；上穿进入、回落至 35 % 阈值离开；剔除过短（<0.02 s）、过长（>Max width）、幅度不足、不应期（默认 2 s）、窗口边缘截断及与 Marker 屏蔽窗重叠的事件；
  - 基线/刺激：Marker 屏蔽窗默认 `[−5 s, +30 s]`（首次载入可继承会话 Step 4 保存的事件前/后窗），屏蔽窗内样本不参与 baseline/SD；
  - 已知数学特性：ratio 的 dF/F0 为除法型非线性量，410 过零/变号时会出现符号翻转，目前只挡了近零分母；如需可改用 `log(ratio)` 或只取 410 同号段。
- **`3. Events` 基线可选 `2. Trace` 窗口**：`RwdEventConfig` 新增 `use_trace_baseline`、`trace_baseline_start_min/end_min`；`EventSignalResult` 新增 `trace_baseline_f0/dff_mean/dff_sd`。勾选时 F0 = 基线窗内原轨迹均值、dF/F0 % = 100·(x−F0)/F0、bm/sd = 该窗内 dF/F0 的均值与 SD（ddof=1），pooled SD 直接用该 SD，`Z-score of Mean dF/F0` 用该 bm/sd；`analysis_params.json` 的 `event_config` 与 `.aafpa` 的 `event_settings.trace_baseline` 均会保存/恢复。
- **测试**：`tests/test_aafpa_core.cpp` 新增自发事件检测（合成 10 Hz/300 s、10 个 3 s 瞬变）、分箱、三路 `average_peri_events`（自洽 + ×2 缩放）、`extract_event_preview` 维度、Events trace-baseline 语义等用例。

---

## English Documentation

**AAFiberPhotometryAnalysis v1.1** is a native **C++20 / Qt6** desktop workstation for fiber photometry preprocessing (**Single Recording Analysis**) and multi-animal / multi-channel event-aligned batch visualization (**Fiber Trace Batch**)<sup>[1, 6]</sup>. Released under the **GNU General Public License v3.0 (GPL-3.0)**.

> **v1.1 note**: this release adds a **`5. Spontaneous Events`** page (sliding-baseline n×SD detection of non-stimulus-locked transients, stimulus-marker masking, drag-to-select analysis window, three-signal 470/410/ratio single-event preview and peri-event means) and a **Trace-baseline option in `3. Events`**; see "v1.1 Changes (relative to v1.0.0)" at the end of this document.

### 0. Download & Installation (Windows 10 / 11 64-bit, Ready to Use)
Download pre-built binaries directly from [**GitHub Releases**](https://github.com/RYCai1997/AAFiberPhotometryAnalysis/releases) (no Python, Qt, or MSYS2 required):
- **Windows Installer (Recommended)**: Download `AAFiberPhotometryAnalysis-v1.0.0-Setup-win64.exe` and run the wizard (supports per-user installation without admin privileges, Start Menu & Desktop shortcuts, and clean uninstallation).
- **Portable Archive**: Download `AAFiberPhotometryAnalysis-v1.0.0-Portable-win64.zip`, extract anywhere, and double-click `AAFiberPhotometryAnalysis.bat` (or `bin\AAFiberPhotometryAnalysis.exe`).

### 1. Key Features
- **Non-Destructive Native Loading**: Directly reads **RWD CSV** (`Fluorescence.csv` + `Events.csv`) and **Inper SQLite** (`data.db`) without ever altering raw recording files. All caches and exported outputs are stored under `<RecordingFolder>/<RecordingFolder>-Analysis/`.
- **Dedicated Pre-Fit Data QC (`3. Data QC`)**: Non-destructive **Artifact Removal** (excises bad segments and auto-splices subsequent traces while preserving unremoved markers and relocating covered markers to the splice point) and **Signal Jump Correction** (subtractive step alignment using baseline/jump medians, optionally extended to end of recording).
- **Structured 3-Step Single-Trace Pretreatment**: `1. Channel, Offset, F0 & Bleaching Correction`<sup>[1–3, 6]</sup> → `2. Valid Data Range (Crop & Zero Time without resetting fits)` → `3. Motion Correction (Regression / Ratio)`<sup>[1, 2, 4, 5, 8–10]</sup>, plus one-click `Reset Trace to Raw`.
- **Saved Analysis Recall (View, Edit & Re-Save)**: Automatically detects and restores saved `analysis_params.json` (v1.1 full parameter snapshot) or `.aafpa` session caches when opening a folder, plus a **`Load Saved Analysis...`** dialog to inspect, edit, and re-export any previously saved channel analysis.
- **Post-Calculation Event Filtering & Smooth Interactive Previews**: Optional post-calculation **Smooth** and `t = 0`-anchored **Downsample** on Event `dF/F0` & `Z-score` (propagated to all exported CSVs & plots), unified `Auto / s / min / h` X-axis scaling (`<= 120` auto rule), cached zero-lag hover crosshairs, and combined `Full Trace + Event Average` preview on the Export tab.
- **Multi-Channel & Multi-Wavelength Batch Analysis + Publication-Ready Plotting**: Auto-detects channels and events, switches cleanly between `Z-score` and `dF/F0 (%)` across `MotionCorrected` / `470` / `410` / `560 nm`, computes group Mean/SD/SEM and trapezoidal AUC<sup>[1, 7, 8]</sup>, and exports white-background pure-black-axis `plot.svg` and high-DPI `plot.png`.
- **Spontaneous Events (`5. Spontaneous Events`)**: Detects non-stimulus-locked transients on `470 dF/F0`, `410 dF/F0` or `Ratio 470/410 dF/F0` (default direction: 470/ratio upward, 410 downward) using a sliding local baseline/SD (default 30 s, robust `median + 1.4826·MAD` or `mean + SD`) and an `n × SD` threshold with hysteresis segmentation; masks `[marker − 5 s, marker + 30 s]` (adjustable) around every existing marker so evoked responses are excluded from both the baseline/SD estimate and the event statistics; supports dragging an analysis window directly on the trace; shows a ±15 s single-event preview and peri-event mean ± SEM for 470, 410 and ratio at the same event times; exports events CSV, quartile-binned stats CSV, peri-event trial matrix CSV, three-signal means CSV, single-event preview CSV, summary TXT and PNG/SVG figures.
- **Selectable Event Baseline (`3. Events`)**: the `Use 2. Trace baseline window instead` checkbox makes per-trial F0 and z-score baseline statistics use the baseline window set in `2. Trace` (e.g. 0–20 min) instead of the pre-stimulus `Baseline` seconds; unchecked keeps the original per-trial behaviour.

---

### 2. End-to-End Workflow

#### Part A: Single Recording Analysis
1. **`1. Data Input`**
   - Open any animal recording folder. If `<Folder>/<Folder>-Analysis/AAFiberPhotometry_session.aafpa` exists, previous parameters, markers, and cached fits are restored automatically; otherwise raw RWD CSV or Inper `data.db` is loaded directly into memory.
   - Mouse wheel zooms the raw trace preview.
2. **`2. Marker Check`**
   - Loads markers (including TTL pulse durations) from RWD `Events.csv` or Inper `data.db`.
   - Add single markers manually or via `Shift + Click` on the plot, generate regular marker trains (interval, duration, count), import CSVs, or multi-select markers (`Click`, `Ctrl+Click`, `Alt+Drag`) and **Right-Click** to batch edit Name, Duration, Time/Shift, or Delete.
   - Built-in **InjectionFinder** uses robust median absolute deviation (MAD) outlier detection<sup>[11]</sup> to locate injection artifacts directly on in-memory RWD or Inper signals.
3. **`3. Data QC`**
   - Runs non-destructively **before** bleaching correction:
     - **Artifact Removal**: Deletes artifact intervals and seamlessly splices subsequent samples; markers outside move with their data while markers inside a removed interval relocate to the splice point.
     - **Signal Jump Correction**: Aligns step shifts on the post-splice timeline by subtracting `(Jump median - Baseline median)` (optionally extended to the end of recording).
4. **`4. Single Trace Analysis`**
   - Includes **`Load Saved Analysis...`** (view, modify, and re-save any exported `analysis_params.json`) and **`Reset Trace to Raw`** in the top bar.
   - **`1. Fit` (3-Step Pipeline)**:
     1. **Offset, F0 & Bleaching Correction**: Choose channel (`CH1`, `CH2`, ...), click **`Auto-Search Offset & F0`** to locate the lowest stable dark floor (`Offset`) and pre-drop stable plateau (`F0`) using sliding-window median/MAD statistics<sup>[11]</sup> (displayed as horizontal guide lines), select a bleaching model—parametric `Double Exponential`, `Single Exponential`, or `Linear` optimized via Levenberg–Marquardt with Soft-L1 robust loss<sup>[1, 6, 9, 10]</sup>, or non-parametric **`Penalized airPLS`**<sup>[2, 3]</sup> (additive or multiplicative form)—and click **`Apply Bleaching Correction`**.
     2. **Valid Data Range**: Crop the valid time interval and click **`Apply Valid Range (Crop & Zero Time)`** so time restarts cleanly at `0` while preserving existing bleaching & motion fits.
     3. **Motion Correction**: Using an isosbestic control channel (e.g., 410 nm)<sup>[1, 4, 5]</sup>, choose Analysis & Reference wavelengths and mode—**`Regression`** (robust Soft-L1 linear motion fit<sup>[1, 2, 4, 8, 10]</sup>) or **`Ratio`** (dual-wavelength ratiometric normalization<sup>[1, 5]</sup>)—then click **`Apply Motion Correction`** to compute `MotionCorrected`.
   - **`2. Trace`**: Inspect raw/fitted/corrected traces, apply display smoothing/downsampling, and compute full-trace `dF/F0` & `Z-score`<sup>[1, 7]</sup>.
   - **`3. Events`**: Aligns `MotionCorrected` together with `470`/`410`/`560` channels by default, computing per-trial `dF/F0` and `Z-score` (own-trial or pooled baseline SD)<sup>[1, 7, 8]</sup>, with optional post-calculation **Smooth** and `t = 0`-anchored **Downsample** propagated to exported CSVs and figures. Includes selectable heatmap LUTs (`Blue-Green-Yellow`, `Jet`, `RdBu_r`, `Parula`, `Plasma`), custom color-scale Min/Max, and synchronized X-axis zooming across curves and heatmaps. **Baseline option**: by default each trial uses the pre-stimulus `Baseline` seconds; checking `Use 2. Trace baseline window instead` switches F0 and z-score baseline statistics to the baseline window configured in `2. Trace` (manual start/end, or the selected marker's pre-marker window), greys out the pre-stimulus seconds field and shows the effective window in a hint line. Note that a baseline window containing stimulus-evoked responses inflates the baseline SD and therefore shrinks z-scores.
   - **`4. Export`**:
     - Displays a stacked **Full Trace + Event Average** preview on the right.
     - Fixed output subfolder name: `output_<AnimalID>_<Channel>_<Wavelength>` inside `<Folder>-Analysis/`.
     - Defaults to the two Batch input CSVs (`Event dF/F0 CSV` and `Event Z-score CSV`); remembers user checkbox preferences and warns if Batch inputs are unchecked.
     - Always writes **`analysis_params.json`** (Schema 1.1 full parameter snapshot for one-click recall & re-editing) and displays an **`Export Successful`** confirmation dialog.

#### Part B: Spontaneous Events (`5. Spontaneous Events`)

After loading a recording in `1. Data Input`, open `5. Spontaneous Events`. The page reuses the session's preprocessing results (same bleaching/motion-correction configuration as `4. Single Trace`; if the session has no saved configuration the page's `Preprocessing` combos `Analysis nm` / `Reference nm` / `Combine` are used). Pick a Channel and a Signal (`470 dF/F0`, `410 dF/F0` or `Ratio 470/410 dF/F0`); switching the Signal sets the default Direction (470/ratio upward, 410 downward), which can still be changed manually.

Detection parameters: `Threshold (× SD)` (default 3.0), `Baseline window` (default 30 s), `Baseline statistic` (`Robust (median + MAD)` or `Mean + SD`), `Smoothing` (default 0.20 s), `Min inter-event`, `Max event width`, `Min amplitude`, `Direction`. The local baseline/SD curve is computed on a coarse grid (~0.5 s stride) and linearly interpolated; events enter when the signal crosses the n×SD threshold and leave when it falls back below 35 % of that threshold.

`Stimulus markers` (enabled by default) masks `[marker − Before, marker + After]` (default 5 s / 30 s, editable) around every marker in the recording: masked samples are excluded from the baseline/SD estimate, any candidate event overlapping a masked window is dropped and counted as `n_rejected_marker`, masked windows are drawn as grey bands on the trace, and the header/summary report `Stimulus masking: … window(s) from … marker(s) | … event(s) suppressed`.

`Analysis window`: type Start/End (min) or tick `Select range by dragging on the trace` and drag horizontally on the trace to set the interval (recalculated on release); `Full recording` restores the whole recording. `Peri-event window` sets `Pre` / `Post` / `Trial baseline` (s) and `Align to` (`Onset` / `Peak`), producing the trial matrix and mean/SEM/median; events clipped by the window edge are excluded.

`Single event preview` lets you step through `Event #` (`<` / `>`) and set `Half window (±)` (default 15 s): the same event is shown at the same time anchor on the 470, 410 and ratio traces (−15…+15 s by default, with an onset/peak dashed line at 0). Ticking `Show only these three preview panels` displays just the three previews plus the three peri-event mean panels.

Three-signal peri-event means use the same event times (onset or peak) for 470, 410 and ratio, interpolate each signal, subtract each trial's `[-Trial baseline, 0)` baseline, and report `mean ± SEM` on three `Peri-event mean — <signal> (n = …, aligned to onset/peak)` panels.

Summary statistics: event count, rate (/min), amplitude mean/median/SD, width and FWHM, IEI mean/median/CV, active fraction, plus `Rejected` counts (duration / refractory / amplitude / window edge / stimulus window); the `Amplitude / interval split` table bins events into quartiles of amplitude and of inter-event interval. `Export results...` writes `spontaneous_<Channel>_<Source>/` (e.g. `spontaneous_CH1_470/`) into the chosen output directory: `…_spontaneous_events.csv`, `…_spontaneous_peri_event.csv`, `…_spontaneous_bins.csv`, `…_peri_event_means.csv` (`time_s,470_mean,470_sem,410_mean,410_sem,ratio_mean,ratio_sem`), `…_event_preview.csv` (`time_s,470_dff_percent,410_dff_percent,ratio_dff_percent`), `…_spontaneous_summary.txt`, and `…_events.png` / `…_events.svg`.

---

#### Part C: Batch Analysis (`6. Fiber Trace Batch`)
1. **Dual-Pane Picker**: Browse folders on the right and transfer selected cohort, animal, or channel folders to the left queue via `<- Add` / `<- Scan Folder`. Multi-channel folders expand automatically; full-trace CSVs are ignored.
2. **Auto-Detection & Filtering**: `Channel (Auto)` and `Event (Auto)` populate automatically from `analysis_params.json`, folder names, and `event_trials_<Event>_*.csv` filenames. Switch freely between `Z-score` and `dF/F0 (%)` and between `MotionCorrected`, `470 nm`, `410 nm`, and `560 nm`.
3. **Fixed-Ratio Preview (`Preview Batch Plot`)**:
   - Computes aligned traces, group Mean/SD/SEM, and per-item signed trapezoidal **AUC** (time-weighted integral in `Z-score·s` or `% dF/F0·s`)<sup>[1, 7, 8]</sup> in memory without writing to disk.
   - The right preview displays a fixed-aspect-ratio white figure canvas (does not stretch on window resize). Hold **`Ctrl + Mouse Wheel`** to zoom the preview (`20%–400%`, displayed as a top-right `Zoom: XX%` badge). Data pan/zoom via mouse wheel/drag is disabled.
   - Customize aspect ratio, single/averaged trace widths, axis width, tick length, tick-to-axis distance, title-to-axis distance, independent fonts & point sizes (all default to `30 pt`), and event marker style (**Dashed Line** above traces with customizable width/dash/gap/color, or **Shadow** below traces with customizable duration/opacity/color).
4. **Explicit Export (`Save Batch`)**:
   - Creates a new subfolder inside your chosen `Output Folder` named `<ParentFolder>_<Metric>_<Event>_<Channel>_<Wavelength>` and writes `plot.svg`, `plot.png` (2× high-DPI white background), `metrics.csv`, `aligned_summary.csv`, and `analysis_parameters.txt`.

---

### 3. Input Format & Folder Naming Conventions

#### Raw Recording Formats
- **RWD**: `Fluorescence.csv` (line 1 metadata, line 2 header with `TimeStamp` and `CH<n>-410` / `CH<n>-470` / `CH<n>-560`, UTF-8 or GB18030) + optional `Events.csv`.
- **Inper**: `data.db` (SQLite3 database; native dual-schema in-memory reader extracting multi-channel fluorescence traces and TTL `Input` timestamps + durations).

#### Folder Hierarchy & Naming Rules
- **Animal recording directory**: `<AnimalID>/` (the directory name is used as `AnimalID`, e.g. `C56`).
- **Single-recording analysis root**: `<AnimalID>/<AnimalID>-Analysis/` (contains `AAFiberPhotometry_session.aafpa`).
- **Fixed Pretreatment export folder**: `<AnimalID>/<AnimalID>-Analysis/output_<AnimalID>_<Channel>_<Wavelength>/` (e.g. `output_C56_CH1_470/`), containing:
  - `analysis_params.json`
  - `event_trials_<Event>_dFF0.csv` (columns: `Time_s`, `MotionCorrected_dF/F0_trial01`, `470_dF/F0_trial01`, `410_dF/F0_trial01`, ...)
  - `event_trials_<Event>_zscore.csv` (columns: `Time_s`, `MotionCorrected_Z-score_trial01`, `470_Z-score_trial01`, `410_Z-score_trial01`, ...)
- **Batch export subfolder**: `<SelectedOutputDir>/<ParentFolder>_<Metric>_<Event>_<Channel>_<Wavelength>/` (e.g. `A_Dagla-cKO_dFF0_shock_CH2_MotionCorrected_470nm/`), containing `plot.svg`, `plot.png`, `metrics.csv`, `aligned_summary.csv`, and `analysis_parameters.txt`.

---

### 4. Build from Source & CLI

#### Build (CMake + Ninja + Qt6)
Dependencies: C++20 compiler, `CMake >= 3.22`, `Qt6 (Core, Gui, Widgets, Svg, Concurrent)`, `Eigen3`, `nlohmann_json`, `SQLite3`.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 8
$env:QT_QPA_PLATFORM = "offscreen"
.\build\test_aafpa_core.exe
```

v1.1 includes **145** core unit tests (the original 112 plus assertions for spontaneous-event detection, binning, three-signal peri-event means, single-event preview dimensions and the Events trace-baseline semantics). A runnable portable build needs the Qt6 runtime; deploy it with `windeployqt6 --release --no-translations --no-system-d3d-compiler --no-opengl-sw bin\AAFiberPhotometryAnalysis.exe`.

#### v1.1 Changes (relative to v1.0.0)

- **New page `5. Spontaneous Events`** (the former `5. Fiber Trace Batch` becomes `6.`):
  - Core: `src/core/spont_events.{hpp,cpp}` (`SpontSignal`/`SpontEventConfig`/`SpontEventResult`/`SpontPeriCurve`, `build_spont_signal`, `detect_spontaneous_events`, `average_peri_events`, `extract_event_preview`, `write_spont_outputs`);
  - UI: `src/ui/page_spont_events.{hpp,cpp}`; navigation/session wiring in `src/ui/main_window.{hpp,cpp}`; drag-to-create region mode in `src/plotting/sci_plot_widget.{hpp,cpp}` (`setRegionCreateEnabled`);
  - Signals: 470/410 reuse `RwdNormalizedData::dff_by_wl`; the ratio is recomputed as `corrected_traces[analysis] / corrected_traces[reference]` with a near-zero guard (`|ref| ≤ max(1e-12, 0.02 × median(|ref|))` → NaN) and then converted to dF/F0 % over the same baseline window. Only dF/F0 % is produced (no global ratio z; global z exists only in `zscore_trace.csv` for the analysis trace and per-wavelength columns);
  - Detection: sliding local baseline/SD (default 30 s; `median + 1.4826·MAD` or `mean + SD`; coarse-grid ~0.5 s sampling then linear interpolation) → `z = ±(y − local_baseline)`, `thr = n×SD`; enter above threshold, leave below 35 % of threshold; reject events that are too short (<0.02 s) or too long (>Max width), below Min amplitude, within the refractory period (default 2 s), clipped by the window edge, or overlapping a marker mask;
  - Stimulus masking defaults to `[−5 s, +30 s]` (first load may inherit the session's saved Step 4 event pre/post windows); masked samples are excluded from the baseline/SD;
  - Known mathematical caveat: the ratio dF/F0 is a non-linear ratio, so sign flips are possible when the reference trace crosses zero; only the near-zero denominator is guarded today (an optional `log(ratio)` variant would address it).
- **Selectable `2. Trace` baseline in `3. Events`**: `RwdEventConfig` gains `use_trace_baseline`, `trace_baseline_start_min/end_min`; `EventSignalResult` gains `trace_baseline_f0/dff_mean/dff_sd`. When enabled, F0 = mean of the raw trace over the baseline window, dF/F0 % = 100·(x−F0)/F0, bm/sd = mean and SD (ddof=1) of that window's dF/F0 %, pooled SD uses that SD directly, and `Z-score of Mean dF/F0` uses that bm/sd. Both `analysis_params.json` (`event_config.use_trace_baseline`, `trace_baseline_start_min/end_min`) and the `.aafpa` session (`event_settings.trace_baseline`) persist the option.

#### CLI Commands
```powershell
bin\AAFiberPhotometryAnalysis.exe --version
bin\AAFiberPhotometryAnalysis.exe inper <data.db_or_dir> [-o out_dir] [--batch] [--overwrite]
bin\AAFiberPhotometryAnalysis.exe injection <Fluorescence.csv> [-e Events.csv] [-o out_dir]
```

---

## 参考文献 / References

1. **Simpson, E. H., Akam, T., Patriarchi, T., Blanco-Pozo, M., Burgeno, L. M., Mohebi, A., Cragg, S. J., & Walton, M. E. (2024).** Lights, fiber, action! A primer on in vivo fiber photometry. *Neuron*, 112(5), 718–739. https://doi.org/10.1016/j.neuron.2023.11.016
2. **Martianova, E., Aronson, S., & Proulx, C. D. (2019).** Multi-fiber photometry to record neural activity in freely-moving animals. *Journal of Visualized Experiments (JoVE)*, (152), e60278. https://doi.org/10.3791/60278
3. **Zhang, Z.-M., Chen, S., & Liang, Y.-Z. (2010).** Baseline correction using adaptive iteratively reweighted penalized least squares. *Analyst*, 135(5), 1138–1146. https://doi.org/10.1039/b922045c
4. **Lerner, T. N., Shilyansky, C., Davidson, T. J., Evans, K. E., Beier, K. T., Zalocusky, K. A., Crow, A. K., Malenka, R. C., Luo, L., Tomer, R., & Deisseroth, K. (2015).** Intact-brain analyses reveal distinct information carried by SNc dopamine subcircuits. *Cell*, 162(3), 635–647. https://doi.org/10.1016/j.cell.2015.07.014
5. **Kim, C. K., Yang, S. J., Pichamoorthy, N., Young, N. P., Kauvar, I., Jennings, J. H., Lerner, T. N., Berndt, A., Lee, S. Y., Ramakrishnan, C., Davidson, T. J., Yuen, E. H., Susman, M., Ganguli, S., & Deisseroth, K. (2016).** Simultaneous fast measurement of circuit dynamics at multiple sites across the mammalian brain. *Nature Methods*, 13(4), 325–328. https://doi.org/10.1038/nmeth.3770
6. **Akam, T., & Walton, M. E. (2019).** pyPhotometry: Open source Python based hardware and software for fiber photometry data acquisition. *Scientific Reports*, 9, 3521. https://doi.org/10.1038/s41598-019-39724-y
7. **Bruno, C. A., O'Brien, C., Bryant, S., Mejaes, J. I., Estrin, D. J., Pizzano, C., & Barker, D. J. (2021).** pMAT: An open-source software suite for the analysis of fiber photometry data. *Pharmacology Biochemistry and Behavior*, 201, 173093. https://doi.org/10.1016/j.pbb.2020.173093
8. **Sherathiya, V. N., Schaid, M. D., Seiler, J. L., Lopez, G. C., & Lerner, T. N. (2021).** GuPPy, a Python toolbox for the analysis of fiber photometry data. *Scientific Reports*, 11, 24212. https://doi.org/10.1038/s41598-021-03626-9
9. **Marquardt, D. W. (1963).** An algorithm for least-squares estimation of nonlinear parameters. *Journal of the Society for Industrial and Applied Mathematics*, 11(2), 431–441. https://doi.org/10.1137/0111030
10. **Triggs, B., McLauchlan, P. F., Hartley, R. I., & Fitzgibbon, A. W. (2000).** Bundle adjustment — A modern synthesis. In *Vision Algorithms: Theory and Practice* (LNCS, Vol. 1883, pp. 298–372). Springer. https://doi.org/10.1007/3-540-44480-7_21
11. **Leys, C., Ley, C., Klein, O., Bernard, P., & Licata, L. (2013).** Detecting outliers: Do not use standard deviation around the mean, use absolute deviation around the median. *Journal of Experimental Social Psychology*, 49(4), 764–766. https://doi.org/10.1016/j.jesp.2013.03.013

---

## 作者与致谢 / Authors & Acknowledgements

- **中文**：本项目由**北京大学李毓龙实验室蔡儒仪博士**开发制作，在 **Codex**、**Gemini** 与 **DeepSeek** 的协助下完成；**李毓龙实验室的谢书博士与王欢博士**参与了本项目的相关工作。本 README 文件由 **Gemini4 Neon** 整理。
- **English**: This project was developed by **Dr. Ruyi Cai** from **Prof. Yulong Li's Lab at Peking University**, with assistance from **Codex**, **Gemini**, and **DeepSeek**. **Dr. Shu Xie** and **Dr. Huan Wang** from **Yulong Li's Lab** also participated in and contributed to this project. This README was organized by **Gemini4 Neon**.

---

## License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see the [LICENSE](LICENSE) file for full details.
