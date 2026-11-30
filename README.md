# stockanalystSystem

程序设计 A 综合实验第 4 题「股票数据的可视化分析」。用 C++17 读取中美股票日线，清洗并保存 CSV，计算技术指标，生成可以在浏览器里离线查看的 K 线报告。中文菜单和命令行共享同一套计算逻辑。

## 下载与运行

从 [Windows x64 发布页](https://github.com/pengcharley24-lgtm/stockanalystSystem/releases/tag/v1.0.0) 下载 `stockanalystSystem.zip`，**先完整解压**，再双击 `stockanalystSystem.exe`。随附的 `samples/` 目录与程序放在同一级。演示和计算均可离线完成，示例图位于 `examples/NVDA.html`。

1. 输入 `1` 查看行情覆盖范围。其中 AAPL 和 NVDA 各有 43 个交易日，688981.SS 有 39 个。
2. 输入 `2`，代码填 `AAPL`，日期填 `2024-11-29`，可核对收盘价 **237.33 美元**。
3. 输入 `3`，指标填 `pct`，市场和日期直接回车，可查看三只股票在样本最后一天的涨跌幅排名。
4. 输入 `5`，代码填 `NVDA`。打开程序显示的 HTML 路径，悬停在 K 线上查看开高低收，向下滚动可读关联新闻。
5. 输入 `7`，代码填 `NVDA`，可比较模型和基线在同一批历史日期上的平均绝对误差。

## 命令行

以下 PowerShell 命令可在解压目录运行。

```powershell
.\stockanalystSystem.exe list
.\stockanalystSystem.exe show 688981.SS 2024-11-07
.\stockanalystSystem.exe rank sharpe ALL 2024-11-29
.\stockanalystSystem.exe rank change CN 2024-11-29
.\stockanalystSystem.exe news NVDA
.\stockanalystSystem.exe chart NVDA ".\reports\NVDA.html"
.\stockanalystSystem.exe export AAPL ".\reports\AAPL.csv"
.\stockanalystSystem.exe anomalies
.\stockanalystSystem.exe model NVDA
```

代码可写为 `AAPL` 或 `US:AAPL`。遇到跨市场重名时使用完整代码。行情查询和排序都可以指定交易日。排序默认取所选市场样本中的最后日期，只纳入该日有记录且指标有效的股票，并显示缺席数。同值按市场与代码排序。价格类字段按 USD、CNY 分组，百分比等无量纲字段可跨市场比较。

## 数据与更新

内置数据为 **2024 年 10–11 月的历史快照**。美股样本始于 10 月 1 日，沪市样本始于 10 月 8 日，三者均截至 11 月 29 日。价格使用供应商日线的开高低收字段，保留四位小数，成交量单位为股；收益率基于这些收盘价，未使用含分红调整的 `adjclose`。币种分别为 USD 和 CNY。

| 数据 | 内容与来源 |
| --- | --- |
| 日行情 | 125 条 OHLCV 记录，取自 Yahoo Finance Chart。[苹果](https://finance.yahoo.com/quote/AAPL/history/)、[英伟达](https://finance.yahoo.com/quote/NVDA/history/)、[中芯国际](https://finance.yahoo.com/quote/688981.SS/history/) |
| 公司公告 | 三条自拟中文摘要，链接指向原始公告。[苹果](https://www.apple.com/newsroom/2024/10/apple-reports-fourth-quarter-results/)、[英伟达](https://nvidianews.nvidia.com/news/nvidia-announces-financial-results-for-third-quarter-fiscal-2025/)、[中芯国际](https://www.smics.com/uploads/672c8ac1/ER_EN.pdf) |
| 行业新闻 | 全球芯片季度销售公告，与 NVDA 和 688981.SS 分别关联。四篇原文合计五条股票关联记录。[美国半导体行业协会（SIA）](https://www.semiconductors.org/global-semiconductor-sales-increase-23-2-in-q3-2024-compared-to-q3-2023-quarter-to-quarter-sales-up-10-7/) |

可以用 PowerShell 7 下载另一个历史区间，也可以直接导入符合格式的 CSV。脚本的结束日期为**不含当日**的上界。

```powershell
pwsh -File .\scripts\fetch-history.ps1 -Start 2024-12-01 -EndExclusive 2025-01-01 -Output december.csv
.\stockanalystSystem.exe import-quotes december.csv
.\stockanalystSystem.exe import-news my-news.csv
```

**行情表头**

```csv
market,symbol,date,open,high,low,close,volume
```

**新闻表头**

```csv
market,symbol,date,source,headline,url
```

使用 UTF-8，每行一条记录。文本中有逗号时用双引号包起，字段内部的双引号写成两个。新闻来源链接使用 HTTPS。程序规范化市场、代码和首尾空格，校验日期、价格范围、成交量及高低价关系。同一市场、代码、日期的行情保留首条有效记录，同一股票的新闻按链接去重。导入结果会报告新增、重复、无效数量，以及前八条错误所在行。

首次启动从可执行文件旁的 `samples/` 读取样本。有效导入会把相应的完整数据表保存到程序旁的 `data/`，下次启动优先读取。可用 `--data-dir` 为不同实验指定独立目录，例如 `stockanalystSystem.exe --data-dir lab-data import-quotes december.csv`。一次只用一个写入进程操作同一数据目录。

## 指标口径

| 字段 | 计算方式 |
| --- | --- |
| `change`、`pct` | 当日与前一交易记录的收盘价之差、简单收益率 × 100 |
| `sharpe` | 最近 20 个日收益率的均值 ÷ 样本标准差 × √252。实验假设无风险利率为 0，两地统一用 252 个年化交易日 |
| `k`、`d`、`j` | 9 日 RSV = 100 × (收盘 − 区间最低) / (区间最高 − 区间最低)。初始 K、D 均为 50。K = (2 × 前 K + RSV) / 3，D = (2 × 前 D + K) / 3，J = 3K − 2D。全平窗口取 RSV = 50 |
| `mid`、`upper`、`lower` | 20 日收盘均值，以及均值上下各 2 个总体标准差 |
| `z` | 当日收益率减去前 20 个收益率的均值，再除以前 20 个收益率的样本标准差。异常筛选展示绝对 Z 值 ≥ 3 的日期 |

窗口按每只股票已有的交易记录滚动。缺少历史记录时不填补交易日；比率分母为零或近零时结果留空。命令行以 `--` 表示不可用，导出的 CSV 使用空字段。

## 进阶实验

岭回归使用截至当日收盘的 1 日和 5 日收益率（百分点）估计下一交易日收益，固定惩罚系数为 1，截距不受惩罚。至少积累 16 组已知目标的训练样本后开始预测。每前进一天，只加入届时已知的收盘数据。

`model` 同时给出模型 MAE 与“次日沿用当日收盘价”的基线 MAE，单位为该股票的报价币种。内置 NVDA 样本可做 21 次带真实次日收盘的检验。最后一行估计对应历史样本结束后的下一交易日。样本仅两个月，适合观察回测方法和误差，不能据此判断长期预测能力。

在发布版的 21 次 NVDA 历史检验中，模型 MAE 为 3.175 美元，基线为 3.013 美元。这批样本上，直接沿用上一次收盘价的平均误差更小。

## 从源码构建

需要支持 C++17 的编译器和 CMake。Windows 使用 Visual Studio 2022 的桌面 C++ 工作负载，配合 CMake 3.21 或更高版本。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\stockanalystSystem.exe list
```

Linux 或 macOS 可使用单配置生成器，编译与测试命令如下。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
(cd build && ctest --output-on-failure)
./build/stockanalystSystem list
```

## 源码与验证

| 路径 | 职责 |
| --- | --- |
| `include/analyst.hpp` | 日线、新闻、分析结果和模块接口 |
| `src/data.cpp` | CSV 清洗、日期校验、去重、持久化 |
| `src/analytics.cpp` | 技术指标、异常分数、逐日岭回归与基线 |
| `src/report.cpp` | HTML/SVG K 线、成交量、布林带、新闻和 CSV |
| `src/main.cpp` | 中文菜单、命令行、查询和同日排名 |
| `tests/tests.cpp` | 人工数列验证、暖启动、零波动、去重、文件往返、转义和逐日回测检查 |
| `scripts/fetch-history.ps1`、`samples/` | 历史行情采集脚本、离线行情和新闻 |
