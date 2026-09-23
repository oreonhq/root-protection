#include "RestorePage.h"
#include "../CliRunner.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QLineEdit>
#include <QTextEdit>
#include <QRadioButton>
#include <QButtonGroup>
#include <QProcess>
#include <QMessageBox>

RestorePage::RestorePage(CliRunner* cli, QWidget* parent) : QWidget(parent), m_cli(cli) {
  auto* lay = new QVBoxLayout(this);
  lay->addWidget(new QLabel("<h2>Restore</h2>"));
  lay->addWidget(new QLabel("Pick a mode, then run. Overlay boots are temporary. Merge is permanent."));

  auto* snapRow = new QHBoxLayout;
  snapRow->addWidget(new QLabel("Snapshot:"));
  m_snap = new QComboBox;
  snapRow->addWidget(m_snap, 1);
  auto* reload = new QPushButton("Reload");
  snapRow->addWidget(reload);
  lay->addLayout(snapRow);

  m_overlay = new QRadioButton("Temporary GRUB overlay boot");
  m_merge = new QRadioButton("Permanent merge onto live /");
  m_files = new QRadioButton("File-level restore from snapshot");
  m_backup = new QRadioButton("Full backup restore to target");
  m_overlay->setChecked(true);
  for (auto* r : {m_overlay, m_merge, m_files, m_backup}) lay->addWidget(r);

  m_paths = new QLineEdit;
  m_paths->setPlaceholderText("paths for file restore, space-separated (e.g. /etc/fstab /usr/bin/foo)");
  lay->addWidget(m_paths);

  auto* bakRow = new QHBoxLayout;
  bakRow->addWidget(new QLabel("Backup id:"));
  m_bakId = new QLineEdit;
  bakRow->addWidget(m_bakId, 1);
  lay->addLayout(bakRow);

  auto* tgtRow = new QHBoxLayout;
  tgtRow->addWidget(new QLabel("Target:"));
  m_target = new QLineEdit("/");
  tgtRow->addWidget(m_target, 1);
  lay->addLayout(tgtRow);

  auto* go = new QPushButton("Run restore");
  lay->addWidget(go);
  m_log = new QTextEdit; m_log->setReadOnly(true);
  lay->addWidget(m_log, 1);

  connect(reload, &QPushButton::clicked, this, &RestorePage::reloadSnaps);
  connect(go, &QPushButton::clicked, this, [this] {
    if (m_backup->isChecked()) {
      if (m_bakId->text().isEmpty()) { QMessageBox::warning(this, "Restore", "backup id required"); return; }
      m_cli->run({"restore-backup", m_bakId->text(), "--target", m_target->text()});
      return;
    }
    if (m_snap->currentData().toInt() <= 0) { QMessageBox::warning(this, "Restore", "pick a snapshot"); return; }
    QString id = QString::number(m_snap->currentData().toInt());
    if (m_overlay->isChecked()) m_cli->run({"rollback", id});
    else if (m_merge->isChecked()) {
      if (QMessageBox::warning(this, "Permanent restore", "Overwrite live root from snapshot?",
          QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
      m_cli->run({"rollback", id, "--merge"});
    } else if (m_files->isChecked()) {
      auto parts = m_paths->text().split(' ', Qt::SkipEmptyParts);
      QStringList args{"restore-files", id};
      args.append(parts);
      m_cli->run(args);
    }
  });
  connect(m_cli, &CliRunner::output, this, [this](const QString& t) {
    if (isVisible()) m_log->append(t.trimmed());
  });
  reloadSnaps();
}

void RestorePage::reloadSnaps() {
  auto* p = new QProcess(this);
  connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this, p](int, QProcess::ExitStatus) {
            m_snap->clear();
            for (auto& line : QString::fromUtf8(p->readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)) {
              if (line.startsWith("#") || line.startsWith("no ")) continue;
              auto parts = line.split('\t');
              if (parts.isEmpty()) continue;
              bool ok = false;
              int id = parts[0].toInt(&ok);
              if (!ok) continue;
              QString label = parts[0];
              if (parts.size() > 2) label += " - " + parts[2];
              if (parts.size() > 5) label += " " + parts[5];
              m_snap->addItem(label, id);
            }
            p->deleteLater();
          });
  p->start("root-protection", {"list"});
}
