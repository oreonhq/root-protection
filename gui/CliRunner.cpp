#include "CliRunner.h"

CliRunner::CliRunner(QObject* parent) : QObject(parent) {}

bool CliRunner::isRunning() const {
  return m_proc && m_proc->state() != QProcess::NotRunning;
}

void CliRunner::cancel() {
  if (m_proc) m_proc->kill();
}

void CliRunner::run(const QStringList& args, bool privileged) {
  if (isRunning()) {
    emit failed("another operation is running");
    return;
  }
  m_out.clear();
  if (m_proc) m_proc->deleteLater();
  m_proc = new QProcess(this);
  connect(m_proc, &QProcess::readyReadStandardOutput, this, [this] {
    auto t = QString::fromUtf8(m_proc->readAllStandardOutput());
    m_out += t;
    emit output(t);
  });
  connect(m_proc, &QProcess::readyReadStandardError, this, [this] {
    auto t = QString::fromUtf8(m_proc->readAllStandardError());
    m_out += t;
    emit output(t);
  });
  connect(m_proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
          this, [this](int code, QProcess::ExitStatus) {
            emit finished(code);
          });
  QString program;
  QStringList full;
  if (privileged) {
    program = "pkexec";
    full << "root-protection" << args;
  } else {
    program = "root-protection";
    full = args;
  }
  m_proc->start(program, full);
  if (!m_proc->waitForStarted(3000)) {
    emit failed("failed to start " + program);
  }
}
