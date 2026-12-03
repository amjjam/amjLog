#pragma once

#include "amjLogCom.H"
#include <QDateTime>
#include <QWidget>
#include <memory>

// Create/destroy and configure on the GUI thread. add(), receive() and
// pushStatus() may be called from worker threads while the widget is alive.
class amjQLog:public QWidget{
  Q_OBJECT
public:
  explicit amjQLog(QWidget *parent=nullptr);
  ~amjQLog() override;
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

  void setCommunicator(amjCom::Client client,int pollIntervalMs=1000);
  // Configure on the GUI thread. The logger must outlive its attachment.
  // nullptr detaches; interval<=0 allows manual polling via poll().
  void setLocalLogger(amjLog::Logger *logger,int pollIntervalMs=1000);
  void setLocalLogger(amjLog::Logger &logger,int pollIntervalMs=1000){
    setLocalLogger(&logger,pollIntervalMs);
  }
  bool receive(amjCom::Packet &packet);
  void pushStatus(amjCom::Status status);
  void addEntry(const amjLog::Entry &entry);
  void setMaximumMessages(int count);
  int maximumMessages() const;

public slots:
  void add(const QString &text);
  void add(const QDateTime &time,const QString &text);
  void addAt(const QDateTime &time,const QString &text);
  void showHistory();
  void poll();

signals:
  void communicationError(const QString &text);

protected:
  void paintEvent(QPaintEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;

private:
  class Impl;
  std::unique_ptr<Impl> impl;
};
