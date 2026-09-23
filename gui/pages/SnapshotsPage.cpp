#include "SnapshotsPage.h"
#include "../CliRunner.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QHeaderView>
#include <QMessageBox>
#include <QProcess>
#include <QMenu>
#include <QToolButton>

SnapshotsPage::SnapshotsPage(CliRunner* cli, QWidget* parent) : QWidget(parent), m_cli(cli) {
  auto* lay = new QVBoxLayout(this);
  lay->setContentsMargins(20, 20, 20, 20);
  lay->setSpacing(12);

  auto* title = new QLabel("Snapshots");
  title->setStyleSheet("font-size:16px; font-weight:600;");
  lay->addWidget(title);

  m_table = new QTableWidget(0, 4);
  m_table->setHorizontalHeaderLabels({"ID", "When", "Reason", "Pinned"});
  m_table->horizontalHeader()->setStretchLastSection(true);
  m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_table->setSelectionMode(QAbstractItemView::SingleSelection);
  m_table->setAlternatingRowColors(true);
  m_table->setShowGrid(false);
  m_table->verticalHeader()->setVisible(false);
  m_table->setContextMenuPolicy(Qt::CustomContextMenu);
  lay->addWidget(m_table, 1);

  auto* row = new QHBoxLayout;
  row->setSpacing(8);
  auto* create = new QPushButton("Snap");
  auto* restore = new QPushButton("Restore");
  auto* del = new QPushButton("Delete");
  auto* more = new QToolButton;
  more->setText("More");
  more->setPopupMode(QToolButton::InstantPopup);
  auto* menu = new QMenu(more);
  menu->addAction("Pin", this, [this] { pinSelected(true); });
  menu->addAction("Unpin", this, [this] { pinSelected(false); });
  menu->addAction("Rollback overlay", this, [this] { rollbackOverlay(); });
  menu->addSeparator();
  menu->addAction("Refresh", this, [this] { refresh(); });
  more->setMenu(menu);
  row->addWidget(create);
  row->addWidget(restore);
  row->addWidget(del);
  row->addWidget(more);
  row->addStretch();
  lay->addLayout(row);

  connect(create, &QPushButton::clicked, this, [this] {
    m_cli->run({"snap", "manual"});
  });
  connect(restore, &QPushButton::clicked, this, [this] {
    int id = selectedId(); if (id < 0) return;
    if (QMessageBox::warning(this, "Restore",
        QString("Restore snapshot #%1 onto live /? Reboot after.").arg(id),
        QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
    m_cli->run({"rollback", QString::number(id), "--merge"});
  });
  connect(del, &QPushButton::clicked, this, [this] {
    int id = selectedId(); if (id < 0) return;
    if (QMessageBox::question(this, "Delete",
        QString("Delete snapshot #%1?").arg(id)) != QMessageBox::Yes) return;
    m_cli->run({"delete", QString::number(id)});
  });
  connect(m_table, &QTableWidget::customContextMenuRequested, this, [this, menu](const QPoint& pos) {
    menu->popup(m_table->viewport()->mapToGlobal(pos));
  });
  connect(m_cli, &CliRunner::finished, this, [this](int) { refresh(); });
  refresh();
}

void SnapshotsPage::pinSelected(bool pin) {
  int id = selectedId(); if (id < 0) return;
  m_cli->run({pin ? "pin" : "unpin", QString::number(id)});
}

void SnapshotsPage::rollbackOverlay() {
  int id = selectedId(); if (id < 0) return;
  m_cli->run({"rollback", QString::number(id)});
}

int SnapshotsPage::selectedId() const {
  auto items = m_table->selectedItems();
  if (items.isEmpty()) return -1;
  return m_table->item(items.first()->row(), 0)->text().toInt();
}

void SnapshotsPage::refresh() {
  auto* p = new QProcess(this);
  connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this, p](int, QProcess::ExitStatus) {
            auto lines = QString::fromUtf8(p->readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
            m_table->setRowCount(0);
            for (auto& line : lines) {
              if (line.startsWith("#") || line.startsWith("no snapshots")) continue;
              auto parts = line.split('\t');
              if (parts.size() < 4) continue;
              int r = m_table->rowCount();
              m_table->insertRow(r);
              m_table->setItem(r, 0, new QTableWidgetItem(parts[0]));
              m_table->setItem(r, 1, new QTableWidgetItem(parts[2]));
              m_table->setItem(r, 2, new QTableWidgetItem(parts[1]));
              m_table->setItem(r, 3, new QTableWidgetItem(parts[3]));
            }
            p->deleteLater();
          });
  p->start("root-protection", {"list"});
}
