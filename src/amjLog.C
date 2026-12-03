#include "amjLog.H"

// These are private, vendored headers. No spdlog/fmt library is linked.
#include <spdlog/details/log_msg.h>
#include <spdlog/formatter.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <mutex>
#include <random>
#include <sstream>
#include <stdexcept>

namespace amjLog {
namespace {

std::filesystem::path filePath(const Config &c,const std::string &filename,const char *suffix){
  if(!filename.empty()) return filename;
  if(c.application.empty() || c.application=="." || c.application==".." ||
     c.application.find('/')!=std::string::npos ||
     c.application.find('\0')!=std::string::npos)
    throw std::invalid_argument("amjLog: application must be a nonempty filename stem");
  const char *state=std::getenv("XDG_STATE_HOME");
  std::filesystem::path base;
  if(state && *state && std::filesystem::path(state).is_absolute()) base=state;
  else{
    const char *home=std::getenv("HOME");
    if(!home || !*home || !std::filesystem::path(home).is_absolute())
      throw std::runtime_error("amjLog: default file output requires absolute XDG_STATE_HOME or HOME");
    base=std::filesystem::path(home)/".local"/"state";
  }
  return base/"amjLog"/(c.application+suffix);
}

using RotatingFileSink=spdlog::sinks::rotating_file_sink_mt;

std::shared_ptr<RotatingFileSink> makeFileSink(const std::filesystem::path &path,const Config &c){
  if(!path.parent_path().empty())
    std::filesystem::create_directories(path.parent_path());
  return std::make_shared<RotatingFileSink>(path.string(),c.file_bytes,c.file_backups);
}

void appendJsonString(spdlog::memory_buf_t &out,spdlog::string_view_t text){
  constexpr char hex[]="0123456789abcdef";
  out.push_back('"');
  fmt::detail::for_each_codepoint(text,[&](uint32_t cp,fmt::string_view bytes){
    if(cp=='"' || cp=='\\'){
      out.push_back('\\');
      out.push_back(static_cast<char>(cp));
    }
    else if(cp<0x20){
      out.append(fmt::string_view("\\u00"));
      out.push_back(hex[cp>>4]);
      out.push_back(hex[cp&0x0f]);
    }
    else if(cp==fmt::detail::invalid_code_point) out.append(fmt::string_view("\\ufffd"));
    else out.append(bytes);
    return true;
  });
  out.push_back('"');
}

class JsonLinesFormatter:public spdlog::formatter{
public:
  std::unique_ptr<spdlog::formatter> clone() const override{
    return std::make_unique<JsonLinesFormatter>();
  }

  void format(const spdlog::details::log_msg &msg,spdlog::memory_buf_t &out) override{
    const auto time=std::chrono::duration_cast<std::chrono::microseconds>(
      msg.time.time_since_epoch()).count();
    fmt::format_to(fmt::appender(out),"{{\"time_us\":{},\"level\":\"{}\",\"source\":",
                   time,levelName(static_cast<Level>(msg.level)));
    appendJsonString(out,msg.logger_name);
    out.append(fmt::string_view(",\"text\":"));
    appendJsonString(out,msg.payload);
    out.append(fmt::string_view("}\n"));
  }
};

size_t entryBytes(const Entry &e){return 25+e.source.size()+e.text.size();}

std::string shortened(const std::string &s,size_t limit){
  if(s.size()<=limit) return s;
  const std::string suffix=" [truncated]";
  size_t n=limit-suffix.size();
  while(n && (static_cast<unsigned char>(s[n])&0xc0)==0x80) --n;
  return s.substr(0,n)+suffix;
}

std::string newRunId(){
  static std::atomic<uint64_t> serial{0};
  std::random_device random;
  std::ostringstream s;
  s<<std::hex<<std::setfill('0');
  for(int i=0;i<4;++i) s<<std::setw(8)<<uint32_t(random());
  s<<'-'<<++serial;
  return s.str();
}

class HistorySink:public spdlog::sinks::base_sink<std::mutex>{
public:
  explicit HistorySink(const Config &c):run(newRunId()),maxCount(c.history_messages),
    maxBytes(c.history_bytes){}

  Response get(const Request &r){
    std::lock_guard<std::mutex> lock(mutex_);
    Response out;
    out.run_id=run;
    const size_t limit=std::clamp<uint32_t>(r.max_messages,1,MaxBatchMessages);
    const bool fresh=r.run_id!=run;
    if(entries.empty()) return out;
    uint64_t cursor=r.after_sequence;
    if(fresh){
      const size_t start=entries.size()>limit?entries.size()-limit:0;
      cursor=entries[start].sequence-1;
    }
    else if(cursor>last){
      // Invalid/future cursor: resynchronize explicitly.
      out.history_lost=true;
      cursor=entries.front().sequence-1;
    }
    else if(cursor<entries.front().sequence-1){
      out.history_lost=true;
      cursor=entries.front().sequence-1;
    }
    out.last_sequence=cursor;
    size_t bytes=128; // Room for the response envelope and run ID
    for(const auto &e:entries){
      if(e.sequence<=cursor) continue;
      const size_t n=entryBytes(e);
      if(out.entries.size()>=limit || bytes+n>MaxBatchBytes) break;
      out.entries.push_back(e);
      bytes+=n;
      out.last_sequence=e.sequence;
    }
    out.more_available=out.last_sequence<last;
    return out;
  }
protected:
  void sink_it_(const spdlog::details::log_msg &msg) override{
    Entry e;
    e.sequence=++last;
    e.time_us=std::chrono::duration_cast<std::chrono::microseconds>(
      msg.time.time_since_epoch()).count();
    e.level=static_cast<Level>(msg.level);
    e.source=shortened(std::string(msg.logger_name.data(),msg.logger_name.size()),256);
    e.text=shortened(std::string(msg.payload.data(),msg.payload.size()),
                     MaxEntryBytes-25-e.source.size());
    bytes+=entryBytes(e);
    entries.push_back(std::move(e));
    while(entries.size()>maxCount || bytes>maxBytes){
      bytes-=entryBytes(entries.front());
      entries.pop_front();
    }
  }
  void flush_() override{}
private:
  std::string run;
  size_t maxCount,maxBytes,bytes=0;
  uint64_t last=0;
  std::deque<Entry> entries;
};

} // namespace

class Logger::Impl{
public:
  mutable std::mutex mutex;
  Config config;
  std::shared_ptr<HistorySink> history;
  std::vector<spdlog::sink_ptr> sinks;

  void setup(const Config &c){
    const bool useFile=c.fileEnabled || !c.filename.empty();
    const bool useJson=c.jsonEnabled || !c.json_filename.empty();
    if(c.history_messages<1 || c.history_bytes<MaxEntryBytes ||
       c.level>Level::Off || ((useFile || useJson) && c.file_bytes==0))
      throw std::invalid_argument("Invalid amjLog configuration");
    const auto textPath=useFile?filePath(c,c.filename,".log"):std::filesystem::path{};
    const auto jsonPath=useJson?filePath(c,c.json_filename,".jsonl"):std::filesystem::path{};
    if(useFile && useJson){
      std::error_code ec;
      if(std::filesystem::weakly_canonical(std::filesystem::absolute(textPath))==
         std::filesystem::weakly_canonical(std::filesystem::absolute(jsonPath)) ||
         std::filesystem::equivalent(textPath,jsonPath,ec))
        throw std::invalid_argument("amjLog: plain text and JSON paths must be distinct");
    }
    Config nextConfig=c;
    // Opening the same path during reconfiguration must see all pending writes.
    for(auto &sink:sinks) sink->flush();
    auto h=std::make_shared<HistorySink>(c);
    std::vector<spdlog::sink_ptr> next{h};
    if(c.console) next.push_back(std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
    if(useFile) next.push_back(makeFileSink(textPath,c));
    for(auto &sink:next) sink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [%l] %v");
    if(useJson){
      auto sink=makeFileSink(jsonPath,c);
      sink->set_formatter(std::make_unique<JsonLinesFormatter>());
      next.push_back(std::move(sink));
    }
    config=std::move(nextConfig);
    history=std::move(h);
    sinks=std::move(next);
  }
};

const char *levelName(Level level) noexcept{
  static const char *names[]={"trace","debug","info","warn","error","critical","off"};
  const auto n=static_cast<unsigned>(level);
  return n<7?names[n]:"unknown";
}

Logger::Logger(const Config &c):impl(new Impl){impl->setup(c);}
Logger::~Logger(){try{flush();}catch(...){}}
void Logger::configure(const Config &c){
  std::lock_guard<std::mutex> lock(impl->mutex);
  impl->setup(c);
}
void Logger::log(Level level,const std::string &text,const std::string &source){
  if(text.empty() || level>=Level::Off) return;
  std::lock_guard<std::mutex> lock(impl->mutex);
  if(level<impl->config.level) return;
  const auto &name=source.empty()?impl->config.source:source;
  spdlog::details::log_msg msg(spdlog::string_view_t(name.data(),name.size()),
    static_cast<spdlog::level::level_enum>(level),
    spdlog::string_view_t(text.data(),text.size()));
  for(auto &sink:impl->sinks) sink->log(msg);
  if(level>=Level::Warn) for(auto &sink:impl->sinks) sink->flush();
}
Response Logger::get(const Request &r) const{
  std::lock_guard<std::mutex> lock(impl->mutex);
  return impl->history->get(r);
}
void Logger::flush(){
  std::lock_guard<std::mutex> lock(impl->mutex);
  for(auto &sink:impl->sinks) sink->flush();
}
Logger &defaultLogger(){static Logger logger; return logger;}
void configure(const Config &c){defaultLogger().configure(c);}
void log(Level l,const std::string &s,const std::string &source){defaultLogger().log(l,s,source);}
void trace(const std::string &s){log(Level::Trace,s);}
void debug(const std::string &s){log(Level::Debug,s);}
void info(const std::string &s){log(Level::Info,s);}
void warn(const std::string &s){log(Level::Warn,s);}
void error(const std::string &s){log(Level::Error,s);}
void critical(const std::string &s){log(Level::Critical,s);}
void flush(){defaultLogger().flush();}

} // namespace amjLog
