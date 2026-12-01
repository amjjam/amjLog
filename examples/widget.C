#include <amjQLog.H>
#include <QApplication>
#include <QMainWindow>
#include <QStatusBar>

int main(int argc,char **argv){
  QApplication app(argc,argv);
  QMainWindow window;
  auto *log=new amjQLog(&window);
  window.statusBar()->addWidget(log,1);
  log->add("Local messages work without a remote logger.");
  window.resize(600,300);
  window.show();
  return app.exec();
}
