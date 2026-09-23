#include "BackupsPage.h"
#include "../CliRunner.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QHeaderView>
#include <QLineEdit>
#include <QFileDialog>
#include <QProcess>
#include <QMessageBox>

BackupsPage::BackupsPage(CliRunner* cli, QWidget* parent) : QWidget(parent), m_cli(cli) {
  auto* lay = new QVBoxLayout(this);
  lay->setContentsMargins(20, 20, 20, 20);
  lay->setSpacing(12);

  auto* title = new QLabel("Backups");
  title->setStyleSheet("font-size:16px; font-weight:600;");
  lay->addWidget(title);

  auto* destRow = new QHBoxLayout;
  destRow->setSpacing(8);
  destRow->addWidget(new QLabel("Destination"));
  m_dest = new QLineEdit("/var/lib/root-protection/backups");
  auto* browse = new QPushButton("Browse");
  destRow->addWidget(m_dest, 1);
  destRow->addWidget(browse);
  lay->addLayout(destRow);

  m_table = new QTableWidget(0, 4);
  m_table->setHorizontalHeaderLabels({"ID", "When", "Size", "Method"});
  m_table->horizontalHeader()->setStretchLastSection(true);
  m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_table->setSelectionMode(QAbstractItemView::SingleSelection);
  m_table->setAlternatingRowColors(true);
  m_table->setShowGrid(false);
  m_table->verticalHeader()->setVisible(false);
  lay->addWidget(m_table, 1);

  auto* row = new QHBoxLayout;
  row->setSpacing(8);
  auto* run = new QPushButton("Backup");
  auto* restore = new QPushButton("Restore");
  auto* refreshBtn = new QPushButton("Refresh");
  row->addWidget(run);
  row->addWidget(restore);
  row->addWidget(refreshBtn);
  row->addStretch();
  lay->addLayout(row);

  connect(browse, &QPushButton::clicked, this, [this] {
    auto d = QFileDialog::getExistingDirectory(this, "Backup destination", m_dest->text());
    if (!d.isEmpty()) m_dest->setText(d);
  });
  connect(run, &QPushButton::clicked, this, [this] {
    m_cli->run({"backup", "--dest", m_dest->text()});
  });
  connect(restore, &QPushButton::clicked, this, [this] {
    auto id = selectedId(); if (id.isEmpty()) return;
    auto target = QFileDialog::getExistingDirectory(this, "Restore target mount", "/mnt");
    if (target.isEmpty()) return;
    if (QMessageBox::question(this, "Restore backup",
        QString("Restore %1 into %2?").arg(id, target)) != QMessageBox::Yes) return;
    m_cli->run({"restore-backup", id, "--target", target, "--dest", m_dest->text()});
  });
  connect(refreshBtn, &QPushButton::clicked, this, &BackupsPage::refresh);
  connect(m_cli, &CliRunner::finished, this, [this](int) { refresh(); });
  refresh();
}

QString BackupsPage::selectedId() const {
  auto items = m_table->selectedItems();
  if (items.isEmpty()) return {};
  return m_table->item(items.first()->row(), 0)->text();
}

void BackupsPage::refresh() {
  auto* p = new QProcess(this);
  connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this, p](int, QProcess::ExitStatus) {
            auto lines = QString::fromUtf8(p->readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
            m_table->setRowCount(0);
            for (auto& line : lines) {
              if (line.startsWith("no backups")) continue;
              auto parts = line.split('\t');
              if (parts.size() < 3) continue;
              int r = m_table->rowCount();
              m_table->insertRow(r);
              for (int c = 0; c < parts.size() && c < 4; ++c)
                m_table->setItem(r, c, new QTableWidgetItem(parts[c]));
            }
            p->deleteLater();
          });
  p->start("root-protection", {"list-backups", "--dest", m_dest->text()});
}
