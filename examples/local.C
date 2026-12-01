#include <amjLog.H>

int main(){
  amjLog::Config config;
  config.source="DataStreamer";
  config.filename="logs/streamer.log";
  amjLog::configure(config);

  amjLog::info("Starting streamer");
  amjLog::warn("Input queue is empty");
  amjLog::flush();
}
