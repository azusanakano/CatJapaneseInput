#if defined(_WIN32) || defined(__linux__)
#include "gui/config_dialog/catj_efficiency_dialog.h"

#include <QCheckBox>
#include <QDate>
#include <QDialog>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <filesystem>
#include <string>

#include "base/system_util.h"
#include "win32/catj/efficiency_log.h"

namespace mozc::gui {
namespace {
using Log = win32::CatjEfficiencyLog;
using Day = Log::Day;

QString Number(uint64_t n) { return QLocale().toString(qulonglong(n)); }

QString Rate(uint64_t hits, uint64_t total) {
  if (!total) return QStringLiteral("—");
  return QStringLiteral("%1%").arg(100.0 * hits / total, 0, 'f', 1);
}

QString KeysPerCharacter(const Day& day) {
  if (!day.characters) return QStringLiteral("—");
  return QString::number(double(day.keys) / day.characters, 'f', 2);
}

void Populate(QTableWidget& table, const Log::Days& days) {
  int row = 0;
  Day total{};
  for (const auto& day : days) {
    if (!day.date) break;
    ++row;
    total.AddCounts(day);
  }
  table.setRowCount(row + 1);
  for (int i = 0; i <= row; ++i) {
    const Day& day = i ? days[i - 1] : total;
    const QString date = i ? QDate::fromString(QString::number(day.date),
        QStringLiteral("yyyyMMdd")).toString(QStringLiteral("yyyy/MM/dd"))
        : QStringLiteral("合計");
    const QStringList values = {date, Number(day.commits), Number(day.characters),
        KeysPerCharacter(day), Rate(day.initial, day.converted),
        Rate(day.top1, day.offered), Rate(day.top3, day.offered),
        Number(day.words), Number(day.pairs)};
    for (int col = 0; col < values.size(); ++col) {
      auto* item = new QTableWidgetItem(values.at(col));
      item->setTextAlignment(Qt::AlignVCenter | (col ? Qt::AlignRight : Qt::AlignLeft));
      if (!i) {
        auto font = item->font();
        font.setBold(true);
        item->setFont(font);
      }
      if (col == 3) {
        item->setToolTip(QStringLiteral("%1 キー / %2 文字")
                             .arg(Number(day.keys), Number(day.characters)));
      } else if (col >= 4 && col <= 6) {
        const uint64_t hits = col == 4 ? day.initial : col == 5 ? day.top1 : day.top3;
        item->setToolTip(QStringLiteral("一致 %1 件 / 対象 %2 件")
            .arg(Number(hits), Number(col == 4 ? day.converted : day.offered)));
      }
      table.setItem(i, col, item);
    }
  }
}
}  // namespace

void ShowCatjEfficiencyDialog(QWidget* parent) {
  const std::string profile = SystemUtil::GetUserProfileDirectory();
  Log log(std::filesystem::path(std::u8string(profile.begin(), profile.end())) /
          L"catj-input-history.bin");
  QDialog dialog(parent);
  dialog.setWindowTitle(QStringLiteral("変換効率の記録と表示"));
  auto* layout = new QVBoxLayout(&dialog);
  auto* enabled = new QCheckBox(QStringLiteral("変換効率を記録する"), &dialog);
  layout->addWidget(enabled);
  auto label = [&](const QString& text) {
    auto* view = new QLabel(text, &dialog);
    view->setWordWrap(true);
    layout->addWidget(view);
    return view;
  };
  label(QStringLiteral("変更はすぐに反映されます。このPCに日付と集計値だけを保存します。"
                       "記録を止めても集計は残ります。\n"
                       "文脈を使わない場合、履歴の学習が無効な場合、シークレットモードや保護された入力欄は対象外です。"));
  auto* summary = label(QString());
  auto* table = new QTableWidget(&dialog);
  table->setColumnCount(9);
  table->setHorizontalHeaderLabels({QStringLiteral("日付"), QStringLiteral("確定数"),
      QStringLiteral("文字数"), QStringLiteral("キー/文字"), QStringLiteral("初回変換"),
      QStringLiteral("予測1位"), QStringLiteral("予測上位3件"),
      QStringLiteral("学習語"), QStringLiteral("うち語の関係")});
  auto* header = table->horizontalHeader();
  header->setMinimumSectionSize(
      header->fontMetrics().horizontalAdvance(QStringLiteral("予測上位3件")) + 14);
  header->setSectionResizeMode(QHeaderView::Stretch);
  header->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  table->verticalHeader()->hide();
  table->setAlternatingRowColors(true);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  layout->addWidget(table, 1);
  label(QStringLiteral("キー/文字は、IMEが処理したキー数を確定文字数で割った値です。\n"
      "初回変換は、空白・変換キーで最初に表示された変換結果と確定文が一致した割合です。\n"
      "予測は、変換・確定直前に表示された候補との一致率です。選択せずに同じ語を確定した場合も含みます。\n"
      "学習語は、予測上位3件とトライ木の先頭候補の両方に一致した件数です。\n"
      "「うち語の関係」は直前の語との学習記録もある件数です。順位への寄与は示しません。"));
  auto* actions = new QHBoxLayout;
  auto* clear = new QPushButton(QStringLiteral("集計を消去…"), &dialog);
  auto* refresh = new QPushButton(QStringLiteral("更新"), &dialog);
  auto* close = new QPushButton(QStringLiteral("閉じる"), &dialog);
  actions->addWidget(clear);
  actions->addStretch();
  actions->addWidget(refresh);
  actions->addWidget(close);
  layout->addLayout(actions);
  close->setDefault(true);
  Log::Days displayed{};
  const auto reload = [&] {
    Log::Days days{};
    bool recording = false;
    const bool ok = log.Read(days, &recording);
    if (ok) enabled->setChecked(recording);
    enabled->setEnabled(ok);
    clear->setEnabled(ok && days.front().commits);
    if (!ok) {
      summary->setText(QStringLiteral("集計を読み込めません。3秒後に再試行します。"));
      return;
    } else if (!days.front().commits) {
      summary->setText(enabled->isChecked()
          ? QStringLiteral("記録中です。日本語を確定すると、3秒以内に集計が表示されます。")
          : QStringLiteral("まだ記録はありません。記録をオンにすると、以降の確定分を集計します。"));
    } else {
      summary->setText(QStringLiteral("記録した直近30日分の集計です。3秒ごとに更新します。各率にマウスを合わせると件数が分かります。"));
    }
    if (table->rowCount() == 0 || displayed != days) {
      Populate(*table, days);
      displayed = days;
    }
  };
  auto warn = [&] {
    QMessageBox::warning(&dialog, dialog.windowTitle(),
                         QStringLiteral("集計ファイルに変更を保存できませんでした。"));
  };
  QObject::connect(enabled, &QCheckBox::clicked, &dialog, [&](bool on) {
    if (!log.SetEnabled(on)) warn();
    reload();
  });
  QObject::connect(clear, &QPushButton::clicked, &dialog, [&] {
    if (QMessageBox::question(&dialog, dialog.windowTitle(),
        QStringLiteral("変換効率の集計をすべて消去しますか？\n単語や語の関係の学習履歴は残ります。"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    if (!log.Reset()) warn();
    reload();
  });
  QObject::connect(refresh, &QPushButton::clicked, &dialog, reload);
  QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
  QTimer timer;
  QObject::connect(&timer, &QTimer::timeout, &dialog, reload);
  timer.start(3000);
  reload();
  dialog.resize(860, 540);
  dialog.exec();
}

}  // namespace mozc::gui
#endif  // _WIN32 || __linux__
