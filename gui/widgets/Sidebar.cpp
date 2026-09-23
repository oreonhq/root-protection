#include "Sidebar.h"
#include <QListWidget>
#include <QVBoxLayout>
#include <QLabel>

Sidebar::Sidebar(QWidget* parent) : QWidget(parent) {
  auto* lay = new QVBoxLayout(this);
  lay->setContentsMargins(12, 16, 12, 16);
  lay->setSpacing(8);
  auto* title = new QLabel("Root Protection");
  title->setStyleSheet("font-weight:600; font-size:13px; padding:2px 4px;");
  lay->addWidget(title);
  m_list = new QListWidget;
  m_list->setObjectName("sidebarList");
  m_list->addItems({"Home", "Snapshots", "Backups", "Settings"});
  m_list->setCurrentRow(0);
  m_list->setFixedWidth(136);
  m_list->setSpacing(2);
  connect(m_list, &QListWidget::currentRowChanged, this, &Sidebar::pageRequested);
  lay->addWidget(m_list, 1);
  setFixedWidth(160);
}

void Sidebar::setCurrentIndex(int index) {
  m_list->setCurrentRow(index);
}
