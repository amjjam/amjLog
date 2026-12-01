#include "amjQLog.H"
#include <QApplication>
#include <QMainWindow>
#include <QStatusBar>
#include <QTableWidget>
#include <cassert>
#include <thread>

struct TestClient:amjCom::_Client{
  amjCom::Packet request;
  bool send(amjCom::Packet &p) override{request=p; return true;}
  void start() override{}
};
struct TestSession:amjCom::_Session{
  amjCom::Packet response;
  bool send(amjCom::Packet &p) override{response=p; return true;}
  void start(std::function<void(amjCom::Session,amjCom::Packet &)>,
             std::function<void(amjCom::Session,amjCom::Status)>) override{}
};

int main(int argc,char **argv){
  QApplication app(argc,argv);
  QMainWindow window;
  auto *log=new amjQLog(&window);
  window.statusBar()->addWidget(log,1);
  window.resize(500,250);
  window.show();
  app.processEvents();
  const int width=window.width();
  log->add(QString(5000,'x'));
  app.processEvents();
  assert(window.width()==width && log->width()>100);
  log->setMaximumMessages(2);
  log->add("repeat"); log->add("repeat"); log->add("");
  log->showHistory();
  auto *table=log->findChild<QTableWidget *>();
  assert(table && table->rowCount()==2);
  assert(table->item(1,3)->text().contains("×2"));
  std::thread worker([&]{log->add("worker thread");});
  worker.join();
  app.processEvents();
  assert(table->rowCount()==2 && table->item(1,3)->text()=="worker thread");
  amjLog::Config config;
  config.console=false;
  amjLog::Logger logger(config);
  amjLogCom::Server server(logger);
  auto client=std::make_shared<TestClient>();
  auto session=std::make_shared<TestSession>();
  log->setCommunicator(client);
  log->pushStatus(amjCom::Status(amjCom::Connected));
  logger.info("remote event");
  client->request.begin();
  assert(server.receive(session,client->request));
  session->response.begin();
  std::thread receiver([&]{assert(log->receive(session->response));});
  receiver.join();
  app.processEvents();
  assert(table->item(1,3)->text()=="remote event");
  assert(table->item(1,2)->text()=="application");
}
