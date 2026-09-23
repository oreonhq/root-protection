#include "SettingsPage.h"
#include "../CliRunner.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QSpinBox>
#include <QFormLayout>
#include <QProcess>

SettingsPage::SettingsPage(CliRunner* cli, QWidget* parent) : QWidget(parent), m_cli(cli) {
  auto* lay = new QVBoxLayout(this);
  lay->setContentsMargins(20, 20, 20, 20);
  lay->setSpacing(12);

  auto* title = new QLabel("Settings");
  title->setStyleSheet("font-size:16px; font-weight:600;");
  lay->addWidget(title);

  m_enabled = new QCheckBox("Protection enabled");
  m_guard = new QCheckBox("Soft root guard");
  m_dnf = new QCheckBox("Snapshot before dnf");
  lay->addWidget(m_enabled);
  lay->addWidget(m_guard);
  lay->addWidget(m_dnf);

  auto* form = new QFormLayout;
  form->setSpacing(8);
  m_daily = new QSpinBox; m_daily->setRange(0, 90); m_daily->setValue(7);
  m_weekly = new QSpinBox; m_weekly->setRange(0, 52); m_weekly->setValue(2);
  m_number = new QSpinBox; m_number->setRange(1, 200); m_number->setValue(10);
  form->addRow("Keep daily", m_daily);
  form->addRow("Keep weekly", m_weekly);
  form->addRow("Keep numbered", m_number);
  lay->addLayout(form);

  auto* row = new QHBoxLayout;
  row->setSpacing(8);
  auto* apply = new QPushButton("Apply");
  auto* enable = new QPushButton("Enable");
  auto* disable = new QPushButton("Disable");
  row->addWidget(apply);
  row->addWidget(enable);
  row->addWidget(disable);
  row->addStretch();
  lay->addLayout(row);

  m_note = new QLabel("Timers ship with the package. Retention prunes oldest non-pinned snaps.");
  m_note->setWordWrap(true);
  m_note->setStyleSheet("color: palette(mid);");
  lay->addWidget(m_note);
  lay->addStretch();

  connect(apply, &QPushButton::clicked, this, [this] {
    m_cli->run({"set",
      QString("general.enabled=%1").arg(m_enabled->isChecked() ? "true" : "false"),
      QString("guard.enabled=%1").arg(m_guard->isChecked() ? "true" : "false"),
      QString("dnf.pre_post_snapshots=%1").arg(m_dnf->isChecked() ? "true" : "false"),
      QString("retention.daily=%1").arg(m_daily->value()),
      QString("retention.weekly=%1").arg(m_weekly->value()),
      QString("retention.number_limit=%1").arg(m_number->value())
    });
  });
  connect(enable, &QPushButton::clicked, this, [this] { m_cli->run({"enable"}); });
  connect(disable, &QPushButton::clicked, this, [this] { m_cli->run({"disable"}); });
  connect(m_cli, &CliRunner::finished, this, [this](int) { reload(); });
  reload();
}

void SettingsPage::reload() {
  auto* p = new QProcess(this);
  connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this, p](int, QProcess::ExitStatus) {
            auto out = QString::fromUtf8(p->readAllStandardOutput());
            m_enabled->setChecked(out.contains("enabled     : yes"));
            m_guard->setChecked(out.contains("guard       : on"));
            m_dnf->setChecked(out.contains("dnf hooks   : on"));
            p->deleteLater();
          });
  p->start("root-protection", {"status"});
}
