#include "SchedulePage.h"
#include "../CliRunner.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QFormLayout>
#include <QTextEdit>
#include <QProcess>

SchedulePage::SchedulePage(CliRunner* cli, QWidget* parent) : QWidget(parent), m_cli(cli) {
  auto* lay = new QVBoxLayout(this);
  lay->addWidget(new QLabel("<h2>Schedule</h2>"));
  lay->addWidget(new QLabel("Daily and weekly timers ship enabled with the package. Retention prunes oldest non-pinned snaps."));

  auto* form = new QFormLayout;
  m_daily = new QSpinBox; m_daily->setRange(0, 90); m_daily->setValue(7);
  m_weekly = new QSpinBox; m_weekly->setRange(0, 52); m_weekly->setValue(2);
  m_number = new QSpinBox; m_number->setRange(1, 200); m_number->setValue(10);
  m_dnf = new QSpinBox; m_dnf->setRange(0, 100); m_dnf->setValue(8);
  form->addRow("Keep daily (timeline)", m_daily);
  form->addRow("Keep weekly", m_weekly);
  form->addRow("Keep numbered snaps", m_number);
  form->addRow("Keep dnf snaps", m_dnf);
  lay->addLayout(form);

  auto* row = new QHBoxLayout;
  auto* apply = new QPushButton("Apply retention");
  auto* prune = new QPushButton("Prune now");
  auto* snapNow = new QPushButton("Run daily snap now");
  row->addWidget(apply); row->addWidget(prune); row->addWidget(snapNow); row->addStretch();
  lay->addLayout(row);

  m_log = new QTextEdit; m_log->setReadOnly(true);
  lay->addWidget(m_log, 1);

  connect(apply, &QPushButton::clicked, this, [this] {
    m_cli->run({"set",
      QString("retention.daily=%1").arg(m_daily->value()),
      QString("retention.weekly=%1").arg(m_weekly->value()),
      QString("retention.number_limit=%1").arg(m_number->value()),
      QString("retention.dnf_limit=%1").arg(m_dnf->value())
    });
  });
  connect(prune, &QPushButton::clicked, this, [this] { m_cli->run({"prune"}); });
  connect(snapNow, &QPushButton::clicked, this, [this] { m_cli->run({"snapshot-daily"}); });
  connect(m_cli, &CliRunner::output, this, [this](const QString& t) {
    if (isVisible()) m_log->append(t.trimmed());
  });
}
