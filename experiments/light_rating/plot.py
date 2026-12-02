"""軽い推定方法の実験のグラフ（SVG）を作る。Python標準ライブラリだけを使う。
使い方：python3 plot.py 実験ディレクトリ（experiments/light_rating）
入力はresults/の生成物、出力はfigures/*.svg。
- 差は、同じ試行どうしの相対差の平均（%）。改善した試行の数とsdはツールチップに出す。
- 色は既定パレットの検証済みの順（青・橙・水色）。生成モデルはプロビット＝青、ロジスティック＝橙＋斜線。
  評価時点ごとの推移の線は手法ごとに水色・青・橙とし、線の種類（実線・破線・点線）でも区別する。
  白地とのコントラストが3:1未満の色があるため、すべての棒・線・点に名前か値のラベルを付ける。
"""
import csv
import math
import statistics as st
import sys
from collections import defaultdict
from html import escape
from pathlib import Path

BLUE, ORANGE, AQUA = "#257de0", "#f47230", "#00b894"
TEXT, TEXT2, GRID, AXIS = "#191919", "#666666", "#e5e5e5", "#999999"
FONT = "Hiragino Sans, 'Hiragino Kaku Gothic ProN', 'Noto Sans CJK JP', 'Yu Gothic', sans-serif"
CHECKPOINTS = list(range(10, 201, 10))

root = Path(sys.argv[1])
results = root / "results"
(root / "figures").mkdir(exist_ok=True)


def read(name):
    return list(csv.DictReader(open(results / name, encoding="utf-8")))


# ---------- SVGの部品 ----------
class Svg:
    def __init__(self, width, height, title, subtitle):
        self.w, self.h = width, height
        self.parts = [f'<rect width="{width}" height="{height}" fill="#ffffff"/>']
        self.text(24, 34, title, size=18, weight="bold")
        self.text(24, 56, subtitle, size=13, color=TEXT2)

    def text(self, x, y, s, size=13, color=TEXT, anchor="start", weight="normal"):
        self.parts.append(f'<text x="{x:.1f}" y="{y:.1f}" font-size="{size}" fill="{color}" '
                          f'text-anchor="{anchor}" font-weight="{weight}">{escape(s)}</text>')

    def line(self, x1, y1, x2, y2, color=GRID, width=1, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.parts.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="{color}" '
                          f'stroke-width="{width}"{d}/>')

    def raw(self, s):
        self.parts.append(s)

    def save(self, name, desc):
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" height="{self.h}" '
                f'viewBox="0 0 {self.w} {self.h}" font-family="{FONT}" role="img">'
                f'<title>{escape(desc)}</title>'
                '<defs><pattern id="hatch" width="6" height="6" patternUnits="userSpaceOnUse" '
                'patternTransform="rotate(45)"><rect width="6" height="6" fill="#ffffff" fill-opacity="0.55"/>'
                '<line x1="0" y1="0" x2="0" y2="6" stroke="#ffffff" stroke-width="2.5"/></pattern></defs>')
        (root / "figures" / name).write_text(head + "".join(self.parts) + "</svg>\n", encoding="utf-8")


def bar(svg, x0, x1, y, h, color, hatch, tip):
    """x0（基準）からx1までの横棒。データ側の端だけ4pxの角丸にする。"""
    left, right = min(x0, x1), max(x0, x1)
    w = max(right - left, 1)
    r = min(4, w / 2, h / 2)
    if x1 >= x0:
        d = (f"M{left:.1f},{y:.1f} H{right - r:.1f} Q{right:.1f},{y:.1f} {right:.1f},{y + r:.1f} "
             f"V{y + h - r:.1f} Q{right:.1f},{y + h:.1f} {right - r:.1f},{y + h:.1f} H{left:.1f} Z")
    else:
        d = (f"M{right:.1f},{y:.1f} H{left + r:.1f} Q{left:.1f},{y:.1f} {left:.1f},{y + r:.1f} "
             f"V{y + h - r:.1f} Q{left:.1f},{y + h:.1f} {left + r:.1f},{y + h:.1f} H{right:.1f} Z")
    svg.raw(f'<g><title>{escape(tip)}</title><path d="{d}" fill="{color}"/>'
            + (f'<path d="{d}" fill="url(#hatch)"/>' if hatch else "") + "</g>")


def legend(svg, x, y, items):
    """items: (色, 斜線か, 名前)。"""
    for color, hatch, name in items:
        svg.raw(f'<rect x="{x}" y="{y - 10}" width="14" height="12" rx="2" fill="{color}"/>')
        if hatch:
            svg.raw(f'<rect x="{x}" y="{y - 10}" width="14" height="12" rx="2" fill="url(#hatch)"/>')
        svg.text(x + 20, y, name, size=12)
        x += 36 + 13 * len(name)


def paired(values, base):
    """試行 -> 値 の2つの辞書から、baseに対する相対差（%）の要約。"""
    assert sorted(values) == sorted(base) and len(values) == 10, (len(values), len(base))
    d = [(values[t] / base[t] - 1) * 100 for t in sorted(values)]
    return {"mean": st.mean(d), "sd": st.stdev(d), "better": sum(v < 0 for v in d), "n": len(d)}


def by_trial(rows, key):
    """比較プログラムの出力（試行ごとの20時点平均）から、手法の指定 -> 試行 -> MSE。"""
    table = defaultdict(dict)
    for r in rows:
        table[key(r)][int(r["trial"])] = float(r["mse"])
    return table


def spec(r):
    return f'{r["method"]}:{r["window"]}:{r["width"]}:{r["sweeps"]}'


# ---------- 図1：組み合わせの比較（基準：Glicko） ----------
combined = {g: by_trial(read(f"ep_{g}_combined.csv"), spec) for g in ("probit", "logistic")}
seconds = defaultdict(list)
for r in read("ep_probit_combined.csv"):
    seconds[spec(r)].append(float(r["seconds"]))
GLICKO = "Glicko(c=0):0:350:0"
rows = [("A", "Glicko＋初期RD 250・rd_growth 5", "Glicko(c=5):0:250:0"),
        ("B", "全履歴推定（収束まで）", "LogitMAP:0:210:0"),
        ("C", "Bを軽量化（3回・直近10時点）", "LogitMAP:10:210:3"),
        ("D", "C＋EP", "LogitEP:10:210:3"),
        ("E", "C＋出来が正規分布のモデル", "ProbitMAP:10:1:3"),
        ("F", "C＋EP＋正規分布のモデル（すべて）", "ProbitEP:10:1:3")]
svg = Svg(1000, 470, "効果があった変更を重ねたときの、Glickoに対するMSEの減少率",
          "評価用10試行の平均。基準はGlicko（初期RD 350・rd_growth 0）。長いほど良い。組み方はスキルマッチで固定")
legend(svg, 24, 86, [(BLUE, False, "プロビットで生成（本実験の条件）"), (ORANGE, True, "ロジスティックで生成")])
X0, X1, Y0, ROW = 400, 900, 112, 54
scale = lambda v: X0 + (X1 - X0) * v / 30
for v in range(0, 31, 5):
    svg.line(scale(v), Y0 - 6, scale(v), Y0 + ROW * len(rows), GRID if v else AXIS)
    svg.text(scale(v), Y0 + ROW * len(rows) + 18, f"{v}%", size=12, color=TEXT2, anchor="middle")
for i, (mark, name, key) in enumerate(rows):
    y = Y0 + i * ROW
    svg.text(24, y + 26, f"{mark}  {name}", size=13)
    for j, (g, color, hatch) in enumerate([("probit", BLUE, False), ("logistic", ORANGE, True)]):
        p = paired(combined[g][key], combined[g][GLICKO])
        reduction = -p["mean"]
        yy = y + 6 + j * 21
        tip = (f"{mark} {name}（{'プロビット' if g == 'probit' else 'ロジスティック'}）：Glickoより"
               f"{reduction:.2f}%小さい（sd {p['sd']:.2f}、改善 {p['better']}/{p['n']}）")
        bar(svg, scale(0), scale(reduction), yy, 18, color, hatch, tip)
        svg.text(scale(reduction) + 6, yy + 14, f"{reduction:.2f}%", size=12)
svg.text(X1, Y0 + ROW * len(rows) + 40, "Glickoに対するMSEの減少率（%）", size=12, color=TEXT2, anchor="end")
svg.save("combined.svg", "効果があった変更を重ねた組み合わせA〜Fの、Glickoに対するMSEの減少率（プロビットとロジスティック）")

# ---------- 図2：評価時点ごとのGlickoに対するMSEの比（プロビット） ----------
curve = defaultdict(lambda: defaultdict(dict))  # 手法 -> 試行 -> 時点 -> MSE
for r in read("ep_probit_curves.csv"):
    curve[spec(r)][int(r["trial"])][int(r["matches_per_player"])] = float(r["mse"])
for r in read("mse.csv"):
    if r["phase"] == "growth_evaluation":
        curve["A"][int(r["trial"])][int(r["matches_per_player"])] = float(r["mse"])
lines = [("A：Glicko＋初期RD 250・rd_growth 5", "A", AQUA, None),
         ("C：全履歴推定を軽量化", "LogitMAP:10:210:3", BLUE, "8 4"),
         ("F：C＋EP＋正規分布のモデル", "ProbitEP:10:1:3", ORANGE, "2 3")]
svg = Svg(1000, 480, "評価時点ごとの、Glickoに対するMSEの比（プロビットで生成）",
          "各人の試合数ごとに、同じ試行のGlicko（初期RD 350）との比を10試行で平均。1より下が良い")
legend(svg, 24, 86, [(c, False, n) for n, _, c, _ in lines])
PX0, PX1, PY0, PY1 = 90, 760, 110, 420
ymin, ymax = 0.4, 1.05
sx = lambda v: PX0 + (PX1 - PX0) * (v - 10) / 190
sy = lambda v: PY1 - (PY1 - PY0) * (v - ymin) / (ymax - ymin)
for v in [0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0]:
    svg.line(PX0, sy(v), PX1, sy(v), AXIS if v == 1.0 else GRID, dash="4 3" if v == 1.0 else None)
    svg.text(PX0 - 8, sy(v) + 4, f"{v:.1f}", size=12, color=TEXT2, anchor="end")
svg.text(PX1 + 8, sy(1.0) + 4, "Glicko（基準）", size=12, color=TEXT2)
for v in [10, 50, 100, 150, 200]:
    svg.text(sx(v), PY1 + 20, str(v), size=12, color=TEXT2, anchor="middle")
svg.text((PX0 + PX1) / 2, PY1 + 42, "各人の試合数", size=12, color=TEXT2, anchor="middle")
for name, key, color, dash in lines:
    ratio = {}
    for cp in CHECKPOINTS:
        ratio[cp] = st.mean(curve[key][t][cp] / curve[GLICKO][t][cp] for t in range(1, 11))
    pts = " ".join(f"{sx(cp):.1f},{sy(ratio[cp]):.1f}" for cp in CHECKPOINTS)
    d = f' stroke-dasharray="{dash}"' if dash else ""
    svg.raw(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="2"{d}/>')
    for cp in CHECKPOINTS:
        svg.raw(f'<g><title>{escape(f"{name}：{cp}試合時点で Glickoの{ratio[cp]:.3f}倍")}</title>'
                f'<circle cx="{sx(cp):.1f}" cy="{sy(ratio[cp]):.1f}" r="7" fill="#ffffff" fill-opacity="0"/>'
                f'<circle cx="{sx(cp):.1f}" cy="{sy(ratio[cp]):.1f}" r="2.5" fill="{color}"/></g>')
    svg.text(sx(200) + 8, sy(ratio[200]) + 4 + (8 if key == "ProbitEP:10:1:3" else -4 if key != "A" else 0),
             f"{name.split('：')[0]} {ratio[200]:.2f}", size=12)
svg.save("curves.svg", "評価時点ごとの、Glickoに対するMSEの比（A・C・F、プロビット）")

# ---------- 図3：精度と計算時間 ----------
points = [("Glicko（基準）", GLICKO), ("A", "Glicko(c=5):0:250:0"), ("B 収束まで", "LogitMAP:0:210:0"),
          ("C", "LogitMAP:10:210:3"), ("D", "LogitEP:10:210:3"), ("E", "ProbitMAP:10:1:3"),
          ("F", "ProbitEP:10:1:3"), ("Fを軽量化なしで", "ProbitEP:0:1:0")]
svg = Svg(1000, 470, "精度と計算時間（プロビットで生成）",
          "横軸は1試行・20時点分の推定時間（対数目盛、6本を同時に計測）。縦軸はGlickoに対するMSEの減少率。左上ほど良い")
QX0, QX1, QY0, QY1 = 90, 900, 90, 400
tmin, tmax = 0.002, 10
qx = lambda t: QX0 + (QX1 - QX0) * (math.log10(t) - math.log10(tmin)) / (math.log10(tmax) - math.log10(tmin))
qy = lambda v: QY1 - (QY1 - QY0) * v / 30
for v in range(0, 31, 5):
    svg.line(QX0, qy(v), QX1, qy(v), AXIS if v == 0 else GRID)
    svg.text(QX0 - 8, qy(v) + 4, f"{v}%", size=12, color=TEXT2, anchor="end")
for t, label in [(0.01, "0.01秒"), (0.1, "0.1秒"), (1, "1秒"), (10, "10秒")]:
    svg.line(qx(t), QY0, qx(t), QY1, GRID)
    svg.text(qx(t), QY1 + 20, label, size=12, color=TEXT2, anchor="middle")
# CとFは時間がほぼ同じで点が重なるため、Cは左下、Fは左上にラベルを置く。DとEも近いので上下に分ける。
offsets = {"A": (10, 4), "B 収束まで": (10, 18), "C": (-10, 16), "D": (10, 18), "E": (-10, -10), "F": (-10, -10),
           "Fを軽量化なしで": (10, -10), "Glicko（基準）": (10, -8)}
for label, key in points:
    t = st.mean(seconds[key])
    reduction = 0.0 if key == GLICKO else -paired(combined["probit"][key], combined["probit"][GLICKO])["mean"]
    x, y = qx(t), qy(reduction)
    svg.raw(f'<g><title>{escape(f"{label}：{t:.3f}秒、Glickoより{reduction:.2f}%小さい")}</title>'
            f'<circle cx="{x:.1f}" cy="{y:.1f}" r="9" fill="#ffffff" fill-opacity="0"/>'
            f'<circle cx="{x:.1f}" cy="{y:.1f}" r="5" fill="{BLUE}" stroke="#ffffff" stroke-width="2"/></g>')
    dx, dy = offsets[label]
    svg.text(x + dx, y + dy, label, size=12, anchor="end" if dx < 0 else "start")
svg.text(QX1, QY1 + 42, "推定の計算時間（秒、対数目盛）", size=12, color=TEXT2, anchor="end")
svg.save("tradeoff.svg", "組み合わせA〜Fの計算時間とGlickoに対するMSEの減少率（プロビット）")

# ---------- 図4：1か所だけ変えたとき（並列の比較） ----------
parallel = {g: by_trial(read(f"ep_{g}_parallel.csv"), spec) for g in ("probit", "logistic")}
BASE = "LogitMAP:0:210:0"
factors = [("更新回数：収束まで → 3回", "LogitMAP:0:210:3"),
           ("固定ラグ：全試合 → 直近10時点", "LogitMAP:10:210:0"),
           ("推論：事後最頻値 → EP", "LogitEP:0:210:0"),
           ("モデル：ロジスティック → 出来が正規分布", "ProbitMAP:0:1:0"),
           ("事前分布：RD 210 → 対数尤度で選んだRD 195", "LogitMAP:0:195:0")]
svg = Svg(1000, 430, "全履歴推定を1か所だけ変えたときのMSEの変化",
          "基準は変更前の全履歴推定（収束まで・全試合・事後最頻値・ロジスティック・RD 210）。評価用10試行の平均。左（負）が良い")
legend(svg, 24, 86, [(BLUE, False, "プロビットで生成（本実験の条件）"), (ORANGE, True, "ロジスティックで生成")])
FX0, FX1, FY0, FROW = 430, 920, 112, 54
lo, hi = -1.0, 2.25
fx = lambda v: FX0 + (FX1 - FX0) * (v - lo) / (hi - lo)
for v in [-1.0, -0.5, 0.0, 0.5, 1.0, 1.5, 2.0]:
    svg.line(fx(v), FY0 - 6, fx(v), FY0 + FROW * len(factors), AXIS if v == 0 else GRID)
    svg.text(fx(v), FY0 + FROW * len(factors) + 18, f"{v:+.1f}%" if v else "0", size=12, color=TEXT2, anchor="middle")
svg.text(fx(0) - 8, FY0 + FROW * len(factors) + 40, "← 良くなる", size=12, color=TEXT2, anchor="end")
svg.text(fx(0) + 8, FY0 + FROW * len(factors) + 40, "悪くなる →", size=12, color=TEXT2)
for i, (name, key) in enumerate(factors):
    y = FY0 + i * FROW
    svg.text(24, y + 26, name, size=13)
    for j, (g, color, hatch) in enumerate([("probit", BLUE, False), ("logistic", ORANGE, True)]):
        yy = y + 6 + j * 21
        if key not in parallel[g]:
            svg.text(fx(0) + 6, yy + 14, "（選ばれた値が210で基準と同じ）", size=12, color=TEXT2)
            continue
        p = paired(parallel[g][key], parallel[g][BASE])
        tip = (f"{name}（{'プロビット' if g == 'probit' else 'ロジスティック'}）：{p['mean']:+.2f}%"
               f"（sd {p['sd']:.2f}、改善 {p['better']}/{p['n']}）")
        bar(svg, fx(0), fx(p["mean"]), yy, 18, color, hatch, tip)
        label = f"{p['mean']:+.2f}%"
        if p["mean"] >= 0:
            svg.text(fx(p["mean"]) + 6, yy + 14, label, size=12)
        else:
            svg.text(fx(p["mean"]) - 6, yy + 14, label, size=12, anchor="end")
svg.save("parallel.svg", "全履歴推定を1か所だけ変えたときのMSEの変化（プロビットとロジスティック）")

# ---------- 図5：Glickoが劣る原因の切り分け（調整用5試行） ----------
diag = defaultdict(list)
for r in read("diagnose.csv"):
    for k in ("Glicko", "Iterated", "PeriodJoint", "WholeHistory", "TrueOpponent"):
        diag[(k, int(r["trial"]))].append(float(r[k]))
variants = [("Glicko", "Glicko（今）", False), ("Iterated", "更新の式を収束まで解く", False),
            ("PeriodJoint", "期間内の対戦を同時に推定", False), ("WholeHistory", "全履歴推定", False),
            ("TrueOpponent", "相手のレートだけ真の値にする（診断用）", True)]
svg = Svg(1000, 390, "Glickoが劣る原因の切り分け（調整用5試行、プロビットで生成）",
          "20時点の平均MSE。短いほど良い。斜線は真の値を使う診断用の条件で、推定方法としては使えない")
DX0, DX1, DY0, DROW = 400, 880, 90, 52
dmax = 0.006
dx = lambda v: DX0 + (DX1 - DX0) * v / dmax
for v in [0, 0.001, 0.002, 0.003, 0.004, 0.005, 0.006]:
    svg.line(dx(v), DY0 - 6, dx(v), DY0 + DROW * len(variants), AXIS if v == 0 else GRID)
    svg.text(dx(v), DY0 + DROW * len(variants) + 18, f"{v:.3f}", size=12, color=TEXT2, anchor="middle")
for i, (key, name, hatch) in enumerate(variants):
    trials = [st.mean(diag[(key, t)]) for t in range(1, 6)]
    assert all(len(diag[(key, t)]) == 20 for t in range(1, 6))
    value = st.mean(trials)
    y = DY0 + i * DROW
    svg.text(24, y + 24, name, size=13)
    bar(svg, dx(0), dx(value), y + 8, 24, BLUE, hatch, f"{name}：{value:.7f}")
    svg.text(dx(value) + 6, y + 25, f"{value:.7f}", size=12)
svg.text(DX1, DY0 + DROW * len(variants) + 40, "20時点の平均MSE", size=12, color=TEXT2, anchor="end")
svg.save("diagnose.svg", "Glickoを1か所ずつ変えた変種と全履歴推定の平均MSE（調整用5試行）")
print("wrote", sorted(p.name for p in (root / "figures").glob("*.svg")))
