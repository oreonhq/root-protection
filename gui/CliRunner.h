#pragma once
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

class CliRunner : public QObject {
  Q_OBJECT
public:
  explicit CliRunner(QObject* parent = nullptr);
  bool isRunning() const;
  void run(const QStringList& args, bool privileged = true);
  void cancel();
  QString lastOutput() const { return m_out; }

signals:
  void output(const QString& text);
  void finished(int code);
  void failed(const QString& err);

private:
  QProcess* m_proc = nullptr;
  QString m_out;
};
