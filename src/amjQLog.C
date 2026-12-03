#include "amjQLog.H"

#include <QAbstractItemView>
#include <QDialog>
#include <QHeaderView>
#include <QMouseEvent>
#include <QPainter>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <exception>
#include <deque>

class amjQLog::Impl{
public:
  struct Row{
    QDateTime time;
    QString text,source;
    amjLog::Level level=amjLog::Level::Info;
    quint64 count=1;
  };
  explicit Impl(amjQLog *q):q(q),client([this](const amjLog::Response &response){
    if(response.history_lost){
      Row row;
      row.time=QDateTime::currentDateTime();
      row.level=amjLog::Level::Warn;
      row.source="amjQLog";
      row.text="Some earlier log messages are no longer available.";
      append(std::move(row));
    }
    for(const auto &e:response.entries) this->q->addEntry(e);
  }){
    localTimer=new QTimer(q);
    QObject::connect(localTimer,&QTimer::timeout,q,[this]{pollLocal();});
    localCatchup=new QTimer(q);
    localCatchup->setSingleShot(true);
    localCatchup->setInterval(25);
    QObject::connect(localCatchup,&QTimer::timeout,q,[this]{pollLocal();});
    timer=new QTimer(q);
    QObject::connect(timer,&QTimer::timeout,q,&amjQLog::poll);
    catchup=new QTimer(q);
    catchup->setSingleShot(true);
    catchup->setInterval(25);
    QObject::connect(catchup,&QTimer::timeout,q,&amjQLog::poll);
  }
  amjQLog *q;
  amjLogCom::Client client;
  QTimer *timer=nullptr,*catchup=nullptr;
  amjLog::Logger *localLogger=nullptr;
  amjLog::Request localRequest;
  QTimer *localTimer=nullptr,*localCatchup=nullptr;
  QDialog *dialog=nullptr;
  QTableWidget *table=nullptr;
  std::deque<Row> rows;
  int maximum=100;
  std::atomic<quint64> generation{0};

  void pollLocal(){
    if(!localLogger) return;
    try{
      const auto response=localLogger->get(localRequest);
      if(response.history_lost){
        Row row;
        row.time=QDateTime::currentDateTime();
        row.level=amjLog::Level::Warn;
        row.source="amjQLog";
        row.text="Some earlier local log messages are no longer available.";
        append(std::move(row));
      }
      for(const auto &entry:response.entries) q->addEntry(entry);
      localRequest.run_id=response.run_id;
      localRequest.after_sequence=response.last_sequence;
      if(response.more_available && !localCatchup->isActive()) localCatchup->start();
    }
    catch(const std::exception &e){
      // Display only: never feed polling errors back into the attached logger.
      q->add(QString("Local logging: ")+QString::fromUtf8(e.what()));
    }
  }

  QColor color(amjLog::Level level) const{
    if(level>=amjLog::Level::Error) return QColor(190,35,35);
    if(level==amjLog::Level::Warn) return QColor(160,100,0);
    return q->palette().color(QPalette::WindowText);
  }
  QString display(const Row &r) const{
    return r.count>1?r.text+QString(" (×%1)").arg(r.count):r.text;
  }
  void updateRow(int i,const Row &r){
    if(!table) return;
    if(i==table->rowCount()) table->insertRow(i);
    const QString values[]={r.time.toString("yyyy/M/d HH:mm:ss"),
      QString::fromLatin1(amjLog::levelName(r.level)),r.source,display(r)};
    for(int col=0;col<4;++col){
      auto *item=table->item(i,col);
      if(!item){item=new QTableWidgetItem; table->setItem(i,col,item);}
      item->setText(values[col]);
      item->setForeground(color(r.level));
    }
    table->resizeRowToContents(i);
  }
  void trim(){
    while(int(rows.size())>maximum){
      rows.pop_front();
      if(table) table->removeRow(0);
    }
  }
  void append(Row row){
    if(row.text.isEmpty()) return;
    // Bound GUI memory as well as row count, including direct local input.
    row.text=row.text.left(8192);
    row.source=row.source.left(256);
    if(!rows.empty() && rows.back().text==row.text &&
       rows.back().source==row.source && rows.back().level==row.level){
      rows.back().time=row.time;
      ++rows.back().count;
      updateRow(int(rows.size())-1,rows.back());
    }
    else{
      rows.push_back(std::move(row));
      updateRow(int(rows.size())-1,rows.back());
      trim();
    }
    q->setToolTip(rows.back().text+"\nClick to view log history");
    q->update();
    if(table && dialog->isVisible()) table->scrollToBottom();
  }
};

amjQLog::amjQLog(QWidget *parent):QWidget(parent),impl(new Impl(this)){
  QSizePolicy policy(QSizePolicy::Expanding,QSizePolicy::Preferred);
  policy.setHorizontalStretch(1);
  setSizePolicy(policy);
  setCursor(Qt::PointingHandCursor);
  setToolTip("Click to view log history");
}
amjQLog::~amjQLog()=default;
QSize amjQLog::sizeHint() const{return QSize(100,fontMetrics().height()+4);}
QSize amjQLog::minimumSizeHint() const{return QSize(0,fontMetrics().height()+4);}

void amjQLog::setCommunicator(amjCom::Client client,int interval){
  ++impl->generation;
  impl->timer->stop();
  impl->catchup->stop();
  impl->client.setEndpoint(std::move(client));
  // Forward Connected via pushStatus(); no unsynchronized Endpoint::status() read.
  if(interval>0) impl->timer->start(interval);
}
void amjQLog::setLocalLogger(amjLog::Logger *logger,int interval){
  impl->localTimer->stop();
  impl->localCatchup->stop();
  if(logger!=impl->localLogger) impl->localRequest=amjLog::Request{};
  impl->localLogger=logger;
  if(!logger) return;
  if(interval>0) impl->localTimer->start(interval);
  impl->pollLocal();
}
bool amjQLog::receive(amjCom::Packet &packet){
  if(!amjLogCom::isLogPacket(packet)) return false;
  if(QThread::currentThread()!=thread()){
    auto copy=packet;
    const auto generation=impl->generation.load();
    QMetaObject::invokeMethod(this,[this,copy,generation]() mutable {
      if(generation==impl->generation.load()) receive(copy);
    },Qt::QueuedConnection);
    return true;
  }
  try{
    impl->client.receive(packet);
    if(impl->client.moreAvailable() && !impl->catchup->isActive()) impl->catchup->start();
  }
  catch(const std::exception &e){emit communicationError(QString::fromUtf8(e.what()));}
  return true;
}
void amjQLog::pushStatus(amjCom::Status status){
  if(QThread::currentThread()!=thread()){
    const auto generation=impl->generation.load();
    QMetaObject::invokeMethod(this,[this,status,generation]{
      if(generation==impl->generation.load()) pushStatus(status);
    },Qt::QueuedConnection);
    return;
  }
  impl->client.status(status);
  if(status.state()!=amjCom::Connected) impl->catchup->stop();
  else poll();
}
void amjQLog::poll(){
  if(QThread::currentThread()!=thread()){
    QMetaObject::invokeMethod(this,[this]{poll();},Qt::QueuedConnection);
    return;
  }
  impl->pollLocal();
  try{impl->client.poll();}
  catch(const std::exception &e){emit communicationError(QString::fromUtf8(e.what()));}
}
void amjQLog::add(const QString &text){addAt(QDateTime::currentDateTime(),text);}
void amjQLog::add(const QDateTime &time,const QString &text){addAt(time,text);}
void amjQLog::addAt(const QDateTime &time,const QString &text){
  if(QThread::currentThread()!=thread()){
    QMetaObject::invokeMethod(this,[this,time,text]{addAt(time,text);},Qt::QueuedConnection);
    return;
  }
  Impl::Row row;
  row.time=time;
  row.text=text;
  impl->append(std::move(row));
}
void amjQLog::addEntry(const amjLog::Entry &entry){
  if(QThread::currentThread()!=thread()){
    QMetaObject::invokeMethod(this,[this,entry]{addEntry(entry);},Qt::QueuedConnection);
    return;
  }
  Impl::Row row;
  row.time=QDateTime::fromMSecsSinceEpoch(entry.time_us/1000);
  row.text=QString::fromUtf8(entry.text.data(),int(entry.text.size()));
  row.source=QString::fromUtf8(entry.source.data(),int(entry.source.size()));
  row.level=entry.level;
  impl->append(std::move(row));
}
void amjQLog::setMaximumMessages(int n){impl->maximum=std::max(1,n); impl->trim();}
int amjQLog::maximumMessages() const{return impl->maximum;}
void amjQLog::paintEvent(QPaintEvent *){
  if(impl->rows.empty()) return;
  const auto &row=impl->rows.back();
  QPainter painter(this);
  painter.setPen(impl->color(row.level));
  const auto area=contentsRect().adjusted(2,0,-2,0);
  const auto text=fontMetrics().elidedText(impl->display(row),Qt::ElideRight,std::max(0,area.width()));
  painter.drawText(area,Qt::AlignLeft|Qt::AlignVCenter,text);
}
void amjQLog::mouseReleaseEvent(QMouseEvent *event){
  if(event->button()==Qt::LeftButton) showHistory();
  QWidget::mouseReleaseEvent(event);
}
void amjQLog::showHistory(){
  if(!impl->dialog){
    impl->dialog=new QDialog(this);
    impl->dialog->setWindowTitle("Log History");
    impl->dialog->resize(900,400);
    auto *layout=new QVBoxLayout(impl->dialog);
    impl->table=new QTableWidget(impl->dialog);
    auto *table=impl->table;
    table->setColumnCount(4);
    table->setHorizontalHeaderLabels({"Time","Level","Source","Message"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setWordWrap(true);
    table->verticalHeader()->hide();
    for(int i=0;i<3;++i) table->horizontalHeader()->setSectionResizeMode(i,QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Stretch);
    layout->addWidget(table);
    for(size_t i=0;i<impl->rows.size();++i) impl->updateRow(int(i),impl->rows[i]);
  }
  impl->dialog->show();
  impl->dialog->raise();
  impl->dialog->activateWindow();
  impl->table->scrollToBottom();
}
