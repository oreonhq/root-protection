#include "MainWindow.h"
#include "CliRunner.h"
#include "widgets/Sidebar.h"
#include "pages/OverviewPage.h"
#include "pages/SnapshotsPage.h"
#include "pages/BackupsPage.h"
#include "pages/SettingsPage.h"
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QWidget>

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  setWindowTitle("Oreon Root Protection");
  resize(900, 580);
  m_cli = new CliRunner(this);

  auto* central = new QWidget;
  auto* lay = new QHBoxLayout(central);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);

  auto* side = new Sidebar;
  m_stack = new QStackedWidget;

  auto* home = new OverviewPage(m_cli);
  auto* snaps = new SnapshotsPage(m_cli);
  auto* backups = new BackupsPage(m_cli);
  auto* settings = new SettingsPage(m_cli);

  m_stack->addWidget(home);
  m_stack->addWidget(snaps);
  m_stack->addWidget(backups);
  m_stack->addWidget(settings);

  connect(side, &Sidebar::pageRequested, m_stack, &QStackedWidget::setCurrentIndex);
  connect(home, &OverviewPage::openSnapshots, this, [this, side] {
    side->setCurrentIndex(1);
    m_stack->setCurrentIndex(1);
  });

  lay->addWidget(side);
  lay->addWidget(m_stack, 1);
  setCentralWidget(central);
  setStatusBar(nullptr);
}
