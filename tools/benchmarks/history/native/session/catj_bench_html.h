#pragma once
#include <ostream>
#include <sstream>
#include "session/catj_bench_results.h"

namespace catj_bench {
inline std::string Escape(std::string_view text) {
  std::string out;
  for (char c : text) {
    if (c=='<') out+="&lt;";
    else if (c=='>') out+="&gt;";
    else if (c=='&') out+="&amp;";
    else out+=c;
  }
  return out;
}
inline void Report(std::ostream& f, const std::vector<Stats>& rows, std::string_view meta) {
  f << R"HTML(<!doctype html><html lang="ja"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>CatJapaneseInput ｜ 履歴容量と応答時間</title>
<style>
*{box-sizing:border-box}body{font:15px/1.65 system-ui,"Yu Gothic UI",sans-serif;color:#162e43;background:#f4f6f9;margin:0}
main{max-width:1160px;margin:auto;padding:32px 3%}h1{font-size:clamp(22px,4vw,34px);margin:.2em 0}h2{font-size:21px;margin:1.5em 0 .5em}
small,strong{color:#05685b}small{font-weight:700;letter-spacing:.1em}p{margin:.4em 0;color:#42566a}
section{overflow-x:auto;background:white;border:1px solid #dce3eb;border-radius:10px}
table{border-collapse:collapse;width:100%;font-variant-numeric:tabular-nums;white-space:nowrap;font-size:14px}
th,td{padding:.8em .7em;text-align:right;border-bottom:1px solid #e4e9ef}
th:first-child{text-align:left}thead{background:#e6edf4;font-size:13px}tbody tr:last-child>*{border-bottom:0}
td:nth-child(4){font-weight:700}.bar{display:inline-block;width:90px;text-align:left;background:#edf1f3;border-radius:3px;margin-right:.7em}
i{display:block;height:7px;background:#087c70;border-radius:3px}.hit{color:#a73810;font-weight:bold}
pre{white-space:pre-wrap;overflow-wrap:anywhere;font-size:13px;padding:1em;background:#fff}
a{color:#07645b}details{margin:1em 0}summary{cursor:pointer}footer{margin:1em 0}
@media print{body{background:white}main{padding:0}td,th{font-size:10px;padding:.6em .3em}.bar{width:48px}section{overflow:visible}}
</style><main><small>CATJAPANESEINPUT　／　HISTORY BENCH</small>
<h1>履歴容量と応答時間</h1><p>変換サーバーの 1 操作を計測。表の時間はすべてミリ秒です。棒は両モードで共通の尺度です。</p>
)HTML" << std::fixed << std::setprecision(3);
  if (rows.front().n<100) f << "<p class='hit'>動作確認用の少数標本です。p99 と最大値が一致しやすいため、比較には通常測定を使ってください。</p>";
  double scale=0.000001;
  for (const auto& s : rows) scale=std::max(scale,s.p95);
  for (bool pred : {true,false}) {
    f << "<h2>" << (pred ? "予測　／　最後のローマ字キー" : "変換　／　Space キー") << "</h2>"
      << "<section><table><thead><tr><th>履歴<th>件数<th>p50<th>p95<th>p95 差<th>p99<th>最大<th>AI 適用<th>全フォールバック<th>期限切れ率</tr></thead><tbody>";
    double baseline=0;
    for (const auto& s : rows) if (s.prediction==pred) {
      if (!s.kib) baseline=s.p95;
      f << "<tr><th>" << s.kib << " KiB<td>" << s.n << "<td>" << s.p50
        << "<td><span class='bar'><i style='width:" << 100*s.p95/scale << "%'></i></span>" << s.p95
        << "<td>" << std::showpos << s.p95-baseline << std::noshowpos << "<td>" << s.p99
        << "<td>" << s.maximum << std::setprecision(2) << "<td><strong>" << s.Percent(s.counts[AI])
        << "%</strong><td>" << s.Percent(s.n-s.counts[AI]) << "%"
        << (s.counts[Deadline] ? "<td class='hit'>" : "<td>") << s.Percent(s.counts[Deadline]) << "%</tr>" << std::setprecision(3);
    }
    f << "</tbody></table></section>";
  }
  f << R"HTML(<p>p95 差は同じモードの 0 KiB との差です。各率の分母はその行の全件です。AI 適用はモデルで候補比較を完了した割合で、順位維持も含みます。</p>
<p>0 KiB は通常の候補を使う基準です。全フォールバックには履歴なしや比較対象外も含みます。採点の時間予算はキー応答全体の上限とは別に設定されています。</p>
<h2>フォールバックの理由別件数と処理失敗率</h2>
<section><table><thead><tr><th>モード<th>KiB<th>履歴なし<th>期限切れ<th>ロック競合<th>比較不能<th>経路外<th>非有限値<th>準備失敗<th>処理失敗率<th>昇格</tr></thead><tbody>)HTML";
  for (const auto& s : rows) {
    f << "<tr><th>" << (s.prediction ? "予測" : "変換") << "<td>" << s.kib;
    for (int i=1;i<ReasonCount;++i) f << "<td>" << s.counts[i];
    f << "<td>" << std::setprecision(2) << s.Percent(s.Failures()) << "%<td>" << s.promoted << "</tr>";
  }
  f << "</tbody></table></section><p>処理失敗率は期限切れ・ロック競合・非有限値・準備失敗の合計を全件で割った値です。昇格は候補を繰り上げた回数です。</p>"
       "<details open><summary>測定条件とビルド情報</summary><pre>" << Escape(meta)
    << "</pre></details><footer><a href='summary.csv'>集計 CSV</a>　<a href='samples.csv'>全試行 CSV</a>　"
       "<a href='environment.txt'>測定条件</a></footer></main></html>";
}
}  // namespace catj_bench
