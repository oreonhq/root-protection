#include "OverviewPage.h"
#include "../CliRunner.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QProcess>

OverviewPage::OverviewPage(CliRunner* cli, QWidget* parent) : QWidget(parent), m_cli(cli) {
  auto* lay = new QVBoxLayout(this);
  lay->setContentsMargins(20, 20, 20, 20);
  lay->setSpacing(12);

  auto* title = new QLabel("Home");
  title->setStyleSheet("font-size:16px; font-weight:600;");
  lay->addWidget(title);

  m_status = new QLabel("Loading...");
  m_status->setWordWrap(true);
  lay->addWidget(m_status);

  m_lastSnap = new QLabel("Last snapshot: -");
  m_lastSnap->setWordWrap(true);
  lay->addWidget(m_lastSnap);

  auto* row = new QHBoxLayout;
  row->setSpacing(8);
  m_toggle = new QPushButton("Enable");
  auto* snap = new QPushButton("Snap now");
  auto* view = new QPushButton("View snapshots");
  row->addWidget(m_toggle);
  row->addWidget(snap);
  row->addWidget(view);
  row->addStretch();
  lay->addLayout(row);
  lay->addStretch();

  connect(m_toggle, &QPushButton::clicked, this, [this] {
    if (m_enabled) m_cli->run({"disable"});
    else m_cli->run({"enable"});
  });
  connect(snap, &QPushButton::clicked, this, [this] {
    m_cli->run({"snap", "manual"});
  });
  connect(view, &QPushButton::clicked, this, &OverviewPage::openSnapshots);
  connect(m_cli, &CliRunner::finished, this, [this](int) { refresh(); });
  refresh();
}

void OverviewPage::refresh() {
  auto* p = new QProcess(this);
  connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this, p](int, QProcess::ExitStatus) {
            auto out = QString::fromUtf8(p->readAllStandardOutput());
            m_enabled = out.contains("enabled     : yes");
            m_status->setText(m_enabled ? "Protection is on" : "Protection is off");
            m_toggle->setText(m_enabled ? "Disable" : "Enable");
            p->deleteLater();
          });
  p->start("root-protection", {"status"});

  auto* lp = new QProcess(this);
  connect(lp, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this, lp](int, QProcess::ExitStatus) {
            auto lines = QString::fromUtf8(lp->readAllStandardOutput())
                           .split('\n', Qt::SkipEmptyParts);
            QString pick;
            for (auto& line : lines) {
              if (line.startsWith("#") || line.startsWith("no ")) continue;
              auto parts = line.split('\t');
              if (parts.size() >= 3)
                pick = QString("#%1  %2  %3").arg(parts[0], parts[2], parts[1]);
            }
            m_lastSnap->setText(pick.isEmpty()
              ? "Last snapshot: none"
              : "Last snapshot: " + pick);
            lp->deleteLater();
          });
  lp->start("root-protection", {"list"});
}
