#include "amjLog.H"
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>
#include <cstdio>

using namespace amjLog;

static std::string readFile(const std::filesystem::path &path){
  std::ifstream input(path,std::ios::binary);
  assert(input);
  return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}

static void testJsonFiles(){
  namespace fs=std::filesystem;
  const auto state=fs::absolute("build/test-json-state");
  fs::remove_all(state);
  const int setState=setenv("XDG_STATE_HOME",state.c_str(),1);
  assert(setState==0);
  const auto dir=state/"amjLog";
  const auto json=dir/"core.jsonl";
  const auto plain=dir/"core.log";

  Config c;
  c.console=false;
  c.application="core";
  Logger log(c);
  assert(!fs::exists(dir));
  c.jsonEnabled=true;
  log.configure(c);
  log.flush();
  assert(readFile(json).empty() && !fs::exists(plain));
  std::string text="a\"\\\n\t";
  text+='\0';
  text+="æ";
  text+=char(0xff);
  log.log(Level::Info,text,"source\n");
  log.debug("filtered");

  c.fileEnabled=true;
  log.configure(c); // Pending JSON entry must survive reopening the same file.
  log.warn("both formats");
  const auto records=readFile(json);
  assert(records.find("\"level\":\"info\",\"source\":\"source\\u000a\",\"text\":"
                      "\"a\\\"\\\\\\u000a\\u0009\\u0000æ\\ufffd\"}\n")!=std::string::npos);
  assert(records.find("\"level\":\"warn\",\"source\":\"application\","
                      "\"text\":\"both formats\"}\n")!=std::string::npos);
  assert(records.find("filtered")==std::string::npos);
  assert(readFile(plain).find(" [application] [warning] both formats\n")!=std::string::npos);

  c.jsonEnabled=false;
  c.fileEnabled=false;
  c.json_filename=(state/"custom"/"events.jsonl").string();
  c.file_bytes=1; // Even an oversized record goes into an empty file.
  c.file_backups=1;
  log.configure(c);
  log.info("rotated");
  log.info("active");
  log.flush();
  const auto backup=readFile(state/"custom"/"events.1.jsonl");
  const auto active=readFile(c.json_filename);
  assert(backup.find("\"text\":\"rotated\"}\n")!=std::string::npos);
  assert(active.find("\"text\":\"active\"}\n")!=std::string::npos);
  assert(readFile(json)==records);

  c.filename=c.json_filename;
  try{
    log.configure(c);
    assert(false);
  }
  catch(const std::invalid_argument &){}
  log.info("after rejected configuration");
  log.flush();
  assert(readFile(state/"custom"/"events.1.jsonl")==active);
}

int main(){
  Config c;
  c.console=false;
  c.history_messages=3;
  Logger log(c);
  auto empty=log.get({});
  assert(!empty.run_id.empty() && empty.last_sequence==0 && empty.entries.empty());
  log.info("");
  log.debug("filtered");
  log.info("one"); log.warn("two"); log.error("three");
  auto first=log.get({});
  assert(first.entries.size()==3 && first.last_sequence==3);
  assert(first.entries[1].level==Level::Warn);
  Request reader{first.run_id,first.last_sequence,1};
  assert(log.get(reader).entries.empty());
  log.info("four"); log.info("five");
  auto next=log.get(reader);
  assert(next.entries.size()==1 && next.entries[0].text=="four" && next.more_available);
  auto other=log.get(reader);
  assert(other.last_sequence==next.last_sequence); // Non-destructive reads
  auto lost=log.get({first.run_id,0,100});
  assert(lost.history_lost && lost.entries.front().sequence==3);
  auto tail=log.get({"",0,2});
  assert(tail.entries.size()==2 && tail.entries.front().sequence==4 && !tail.history_lost);
  auto future=log.get({first.run_id,999,100});
  assert(future.history_lost && future.last_sequence==5);
  log.configure(c);
  auto restarted=log.get(reader);
  assert(restarted.run_id!=first.run_id && restarted.last_sequence==0);

  c.history_messages=1000;
  c.history_bytes=1024*1024;
  log.configure(c);
  for(int i=0;i<100;++i) log.log(Level::Info,std::string(20000,'x'),std::string(500,'s'));
  auto batch=log.get({"",0,100});
  assert(batch.more_available && batch.entries.size()<100);
  size_t bytes=128;
  for(const auto &e:batch.entries){
    size_t n=25+e.text.size()+e.source.size();
    assert(n<=MaxEntryBytes);
    bytes+=n;
    assert(e.text.find("[truncated]")!=std::string::npos);
  }
  assert(bytes<=MaxBatchBytes);
  size_t count=batch.entries.size();
  while(batch.more_available){
    batch=log.get({batch.run_id,batch.last_sequence,100});
    count+=batch.entries.size();
  }
  assert(count==100);
  c.history_bytes=MaxEntryBytes;
  log.configure(c);
  log.info(std::string(20000,'x')); log.info(std::string(20000,'y'));
  assert(log.get({}).entries.size()==1);

  c.history_bytes=1024*1024;
  c.history_messages=1000;
  log.configure(c);
  std::vector<std::thread> threads;
  for(int i=0;i<4;++i) threads.emplace_back([&]{for(int j=0;j<200;++j) log.info("concurrent");});
  for(auto &t:threads) t.join();
  auto concurrent=log.get({"",0,1000});
  assert(concurrent.entries.size()==800);
  for(size_t i=0;i<800;++i) assert(concurrent.entries[i].sequence==i+1);

  c.filename="build/test-output.log";
  c.file_bytes=200;
  c.file_backups=2;
  log.configure(c);
  for(int i=0;i<30;++i) log.info("file rotation test line "+std::to_string(i));
  log.flush();
  assert(std::ifstream(c.filename).good());
  assert(std::ifstream("build/test-output.1.log").good());
  testJsonFiles();
  std::cout<<"Core tests passed: history, readers, limits, restart, concurrency, file rotation, JSON\n";
}
