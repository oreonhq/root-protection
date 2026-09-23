#pragma once
#include <QWidget>
class CliRunner;
class QTableWidget;
class QLineEdit;

class BackupsPage : public QWidget {
  Q_OBJECT
public:
  explicit BackupsPage(CliRunner* cli, QWidget* parent = nullptr);
private:
  void refresh();
  QString selectedId() const;
  CliRunner* m_cli;
  QTableWidget* m_table;
  QLineEdit* m_dest;
};
