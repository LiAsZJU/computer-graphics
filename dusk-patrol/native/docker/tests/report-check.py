#!/usr/bin/env python3
"""核对探针生成的设备能力报告是否自洽。

用法: report-check.py <report.md> [<probe.log>]

任何一条不满足即退出码 1：
  1. 报告是合法 UTF-8（printf 风格的 %s 误传 std::string 会产生乱码，开发中出现过两次）
  2. 带 ★ 前缀的门槛项行数 == 摘要「通过 X / 未通过 Y」== 总计里声明的门槛项数量
  3. 运行完整性：有阶段没有执行时，自动判定必须说明「测试不完整」；有 GL 上下文（有窗口）而 GLES 功能测试没有完整执行时，
     自动判定必须是「无法判定渲染路线」——没有窗口时探针优先给「显示栈不可用」/「上下文创建失败」，这本身就是结论，不要求「无法判定」。
     所有阶段都执行时，自动判定不能再出现「测试不完整」。阶段表必须正好是 10 个阶段各一行（不缺、不重复），
     run_completeness 检查项必须存在且与阶段表一致（全部"已执行"才是 PASS；没执行的阶段要一个不漏地列在说明里）
  4. 用 --script 生成的报告必须标明「开发机脚本化自检」
  5. 性能推荐（提供 probe.log 时）：推荐的档位 == 第一个采样充分且 p95 落在场景预算内的档位；
     一个都没有时退到「只看压力着色器」，再没有就是「所有档位都不达标」。采样不足的档位不能是 PASS
"""
import re
import sys

STAGES = ["平台探测", "SDL 初始化", "图形上下文", "GLES 能力查询", "GLES 功能测试",
          "显示放大读回", "输入与震动", "音频", "性能", "上下文重建"]
TIERS = ["LEVEL0 512x384", "LEVEL1 341x256", "PLAN High 320x240", "PLAN Low 256x192"]
FRAME_MS = 33.4


def check(report_path, log_path):
    """返回不自洽之处的列表；空列表表示全部通过。过程中把核对到的数据打印出来。"""
    problems = []
    raw = open(report_path, "rb").read()
    try:
        text = raw.decode("utf-8", errors="strict")
    except UnicodeDecodeError as e:
        print("FAIL  utf-8：%s" % e)
        return ["报告不是合法 UTF-8：%s" % e]
    print("ok    utf-8")
    lines = text.split("\n")
    checkpoint = "这是探测中途的检查点" in text

    # ---- 2. 门槛项计数
    starred = [l for l in lines if l.startswith("| ★ ")]
    passed = [l for l in starred if "| **PASS** |" in l]
    m = re.search(r"通过 (\d+) / 未通过 (\d+)", text)
    n = re.search(r"带 ★ 前缀的检查项（共 (\d+) 项）", text)
    if m and n:
        ok = int(m.group(1)) == len(passed) and int(m.group(2)) == len(starred) - len(passed) and int(n.group(1)) == len(starred)
        if not ok:
            problems.append("门槛项计数不自洽：摘要 通过 %s / 未通过 %s，声明 %s 项，实际带 ★ 的行 %d（其中 PASS %d）"
                            % (m.group(1), m.group(2), n.group(1), len(starred), len(passed)))
    elif starred or "自动判定" in text:
        problems.append("找不到摘要里的门槛项合计，但报告里有门槛项或自动判定")
    print("ok   门槛项计数：通过 %s / 未通过 %s，共 %s 项" % (m and m.group(1), m and m.group(2), n and n.group(1)))

    # ---- 3. 运行完整性
    verdict = next((l for l in lines if l.startswith("**自动判定**")), "")
    if not verdict and not checkpoint:
        problems.append("找不到自动判定")
    if "探针参数：`--script" in text and "开发机脚本化自检" not in text:
        problems.append("用 --script 生成的报告没有标明「开发机脚本化自检」")

    def stage(name):
        mm = re.search(r"^\| %s \| (.+?) \|$" % re.escape(name), text, re.M)
        return mm.group(1) if mm else None

    stage_rows = re.findall(r"^\| (%s) \| (.+?) \|$" % "|".join(re.escape(s) for s in STAGES), text, re.M)
    names = [a for a, _ in stage_rows]
    not_done = ["%s：%s" % (a, b) for a, b in stage_rows if not b.startswith("已执行")]
    nd_names = [a for a, b in stage_rows if not b.startswith("已执行")]
    es = re.search(r"实际 GLES 版本 \| \*\*(\d+)\.", text)
    gl_tests = stage("GLES 功能测试")
    # 没有窗口 / 没有上下文时探针优先给「显示栈不可用」或「上下文创建失败」：这本身就是"不进入移植"的结论，
    # 不必再要求「无法判定渲染路线」；有窗口而功能测试没跑完时才必须说「无法判定」
    no_display = "显示栈不可用" in verdict or "上下文创建失败" in verdict
    if gl_tests is not None and es and int(es.group(1)) >= 3 and not gl_tests.startswith("已执行"):
        if no_display:
            print("ok   没有窗口 -> 自动判定为「显示栈不可用」/「上下文创建失败」（不要求「无法判定」）")
        elif "无法判定渲染路线" not in verdict:
            problems.append("GLES 功能测试没有完整执行（%s），自动判定却没有说「无法判定渲染路线」" % gl_tests)
        else:
            print("ok   功能测试未完整执行 -> 自动判定为「无法判定」")
    if not_done and not checkpoint and "测试不完整" not in verdict and "无法判定" not in verdict and not no_display:
        problems.append("有阶段没有执行（%s），自动判定却没有说明" % "；".join(not_done))
    if not not_done and "测试不完整" in verdict and "运行完整性" in text:
        problems.append("所有阶段都已执行，自动判定却仍然说「测试不完整」")
    print("ok   运行完整性：%d 个阶段，未执行 %d 个" % (len(stage_rows), len(not_done)))

    # ---- 3b. 阶段表与运行完整性检查项（检查点报告的阶段还没跑完，没有 run_completeness，不核对）
    if not checkpoint:
        missing = [s for s in STAGES if s not in names]
        dup = sorted(set(n for n in names if names.count(n) > 1))
        if missing:
            problems.append("阶段表缺少阶段：%s" % "、".join(missing))
        if dup:
            problems.append("阶段表里有重复的阶段：%s" % "、".join(dup))
        rc_row = next((l for l in lines if "(`run_completeness`)" in l), None)
        sum_row = next((l for l in lines if l.startswith("| 运行完整性（所有阶段都已执行） |")), None)
        if sum_row is None:
            problems.append("摘要里没有「运行完整性」一行")
        if rc_row is None:
            problems.append("报告里没有 run_completeness 检查项")
        else:
            rc_pass = "| **PASS** |" in rc_row
            detail = rc_row.strip().strip("|").split("|")[-1].strip()
            if rc_pass != (not nd_names):
                problems.append("运行完整性检查项与阶段表不一致：检查项是 %s，阶段表里未执行 %d 个阶段" % ("PASS" if rc_pass else "非 PASS", len(nd_names)))
            if rc_pass:
                if detail != "%d 个阶段全部执行" % len(STAGES):
                    problems.append("运行完整性 PASS 的说明应是「%d 个阶段全部执行」，实际：%s" % (len(STAGES), detail[:80]))
            elif sorted(d.split("：", 1)[0].strip() for d in detail.split("；")) != sorted(nd_names):
                problems.append("运行完整性说明里列出的阶段与阶段表不一致：%s" % detail[:80])
            if sum_row is not None:
                s_status = re.sub(r"[*\s]", "", sum_row.split("|")[2])
                c_status = re.sub(r"[*\s]", "", rc_row.split("|")[2])
                if s_status != c_status:
                    problems.append("摘要的运行完整性是 %s，检查项却是 %s" % (s_status, c_status))

    # ---- 4. 性能推荐
    perf_rows = [l for l in lines if "(`perf_" in l]
    for l in perf_rows:
        if ("采样不足" in l or "没有完成任何一帧" in l) and "| **PASS** |" in l:
            problems.append("采样不足的档位被判成 PASS：%s" % l[:80])
    if log_path:
        data = {}
        pat = re.compile(r"\[perf\] (LEVEL0 \S+|LEVEL1 \S+|PLAN High \S+|PLAN Low \S+)\s+frames=\s*(\d+) avg=\s*([\d.]+) p95=\s*([\d.]+)\s+budget ([\d.]+) ms: (\w+)")
        for l in open(log_path, encoding="utf-8", errors="replace"):
            mm = pat.search(l)
            if mm:  # 带垂直同步的档位标签后面是 " + vsync"，匹配不上，自然被排除
                data[mm.group(1)] = {"frames": int(mm.group(2)), "p95": float(mm.group(4)), "budget": float(mm.group(5)), "status": mm.group(6)}
        for t in TIERS:
            if t not in data:
                problems.append("probe.log 里没有档位 %s 的 [perf] 数据" % t)
        budget_tier = next((t for t in TIERS if data.get(t, {}).get("status") == "within"), None)
        stress_tier = next((t for t in TIERS if data.get(t, {}).get("status") != "insufficient" and data.get(t, {}).get("p95", 1e9) <= FRAME_MS), None)
        rec = next((l for l in lines if "(`perf_recommendation`)" in l), None)
        if rec is None:
            problems.append("报告里没有 perf_recommendation")
        else:
            rec_pass = "| **PASS** |" in rec
            if budget_tier:
                if budget_tier not in rec:
                    problems.append("应推荐场景预算内的最高档位 %s，实际：%s" % (budget_tier, rec[:90]))
                if not rec_pass and "循环上限已降为" not in rec:
                    problems.append("推荐了预算内的档位，但状态不是 PASS：%s" % rec[:90])
                expected = budget_tier
            elif stress_tier:
                if stress_tier not in rec or rec_pass:
                    problems.append("没有档位落在场景预算内：应说明只看压力着色器的最高档位 %s 且状态为 WARN，实际：%s" % (stress_tier, rec[:90]))
                expected = "STRESS-ONLY " + stress_tier
            else:
                if any(t in rec for t in TIERS) or rec_pass:
                    problems.append("没有档位达标，推荐一行不应出现档位名，实际：%s" % rec[:90])
                expected = "NONE"
            print("ok   性能推荐：%s" % expected)
            for t in TIERS:
                d = data.get(t)
                if d:
                    print("        %-20s frames=%3d p95=%6.1f  %s" % (t, d["frames"], d["p95"], d["status"]))
    return problems


if __name__ == "__main__":
    if len(sys.argv) < 2 or len(sys.argv) > 3:
        print(__doc__)
        sys.exit(2)
    sys.stdout.reconfigure(encoding="utf-8")  # 容器里可能没有 UTF-8 locale
    found = check(sys.argv[1], sys.argv[2] if len(sys.argv) == 3 else None)
    for p in found:
        print("FAIL  %s" % p)
    sys.exit(1 if found else 0)
