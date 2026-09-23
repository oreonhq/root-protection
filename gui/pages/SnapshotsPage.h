#pragma once
#include <QWidget>
class CliRunner;
class QTableWidget;

class SnapshotsPage : public QWidget {
  Q_OBJECT
public:
  explicit SnapshotsPage(CliRunner* cli, QWidget* parent = nullptr);
private:
  void refresh();
  int selectedId() const;
  void pinSelected(bool pin);
  void rollbackOverlay();
  CliRunner* m_cli;
  QTableWidget* m_table;
};
