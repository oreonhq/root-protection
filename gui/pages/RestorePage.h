#pragma once
#include <QWidget>
class CliRunner;
class QComboBox;
class QLineEdit;
class QTextEdit;
class QRadioButton;

class RestorePage : public QWidget {
  Q_OBJECT
public:
  explicit RestorePage(CliRunner* cli, QWidget* parent = nullptr);
private:
  void reloadSnaps();
  CliRunner* m_cli;
  QComboBox* m_snap;
  QRadioButton* m_overlay;
  QRadioButton* m_merge;
  QRadioButton* m_files;
  QRadioButton* m_backup;
  QLineEdit* m_paths;
  QLineEdit* m_bakId;
  QLineEdit* m_target;
  QTextEdit* m_log;
};
