#include "ProtectionPage.h"
#include "../CliRunner.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QTextEdit>
#include <QProcess>
#include <QFile>

ProtectionPage::ProtectionPage(CliRunner* cli, QWidget* parent) : QWidget(parent), m_cli(cli) {
  auto* lay = new QVBoxLayout(this);
  lay->addWidget(new QLabel("<h2>Protection</h2>"));
  lay->addWidget(new QLabel("Soft guard warns on catastrophic interactive root commands. It never blocks dnf/rpm."));

  m_enabled = new QCheckBox("Protection enabled (timers + hooks)");
  m_guard = new QCheckBox("Soft interactive root guard");
  m_watch = new QCheckBox("Critical-path watch (auto-snap on mass changes)");
  m_dnf = new QCheckBox("Automatic snapshot before dnf transactions");
  lay->addWidget(m_enabled);
  lay->addWidget(m_guard);
  lay->addWidget(m_watch);
  lay->addWidget(m_dnf);

  auto* row = new QHBoxLayout;
  auto* apply = new QPushButton("Apply");
  auto* enable = new QPushButton("Enable now");
  auto* disable = new QPushButton("Disable");
  row->addWidget(apply); row->addWidget(enable); row->addWidget(disable); row->addStretch();
  lay->addLayout(row);

  lay->addWidget(new QLabel("Intercepted patterns (read-only):"));
  m_patterns = new QTextEdit; m_patterns->setReadOnly(true);
  lay->addWidget(m_patterns, 1);
  m_hint = new QLabel;
  m_hint->setWordWrap(true);
  lay->addWidget(m_hint);

  connect(apply, &QPushButton::clicked, this, [this] {
    QStringList args{"set",
      QString("general.enabled=%1").arg(m_enabled->isChecked() ? "true" : "false"),
      QString("guard.enabled=%1").arg(m_guard->isChecked() ? "true" : "false"),
      QString("watch.enabled=%1").arg(m_watch->isChecked() ? "true" : "false"),
      QString("dnf.pre_post_snapshots=%1").arg(m_dnf->isChecked() ? "true" : "false")
    };
    m_cli->run(args);
  });
  connect(enable, &QPushButton::clicked, this, [this] { m_cli->run({"enable"}); });
  connect(disable, &QPushButton::clicked, this, [this] { m_cli->run({"disable"}); });
  connect(m_cli, &CliRunner::finished, this, [this](int) { reload(); });

  QFile f("/usr/share/root-protection/patterns.toml");
  if (!f.exists()) f.setFileName("/etc/root-protection/patterns.toml");
  if (f.open(QIODevice::ReadOnly)) m_patterns->setPlainText(QString::fromUtf8(f.readAll()));
  else m_patterns->setPlainText("rm -rf /\nmkfs /dev/...\ndd of=/dev/...\nwipefs, shred, sgdisk --zap\n(install package for full patterns.toml)");

  m_hint->setText("Type CONFIRM when the guard asks. Set FORCE=1 to skip once. Package managers are allowlisted.");
  reload();
}

void ProtectionPage::reload() {
  auto* p = new QProcess(this);
  connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this, p](int, QProcess::ExitStatus) {
            auto out = QString::fromUtf8(p->readAllStandardOutput());
            m_enabled->setChecked(out.contains("enabled     : yes"));
            m_guard->setChecked(out.contains("guard       : on"));
            m_watch->setChecked(out.contains("watch       : on"));
            m_dnf->setChecked(out.contains("dnf hooks   : on"));
            p->deleteLater();
          });
  p->start("root-protection", {"status"});
}
