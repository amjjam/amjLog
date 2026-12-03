#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace amjLog {

enum class Level:uint8_t {Trace,Debug,Info,Warn,Error,Critical,Off};
const char *levelName(Level level) noexcept;

inline constexpr uint32_t MaxBatchMessages=1000;
inline constexpr size_t MaxBatchBytes=64*1024;
inline constexpr size_t MaxEntryBytes=8192;

struct Entry{
  uint64_t sequence=0;
  int64_t time_us=0;
  Level level=Level::Info;
  std::string source;
  std::string text;
};

struct Request{
  std::string run_id;
  uint64_t after_sequence=0;
  uint32_t max_messages=100;
};

struct Response{
  std::string run_id;
  uint64_t last_sequence=0;
  bool more_available=false;
  bool history_lost=false;
  std::vector<Entry> entries;
};

struct Config{
  std::string source="application";
  Level level=Level::Info;
  bool console=true;
  std::string filename;                  // Explicit path enables plain text output
  size_t file_bytes=5*1024*1024;
  size_t file_backups=3;
  size_t history_messages=1000;
  size_t history_bytes=1024*1024;         // Encoded entry bytes, not allocator overhead
  std::string application;               // Filename stem for default file output
  bool fileEnabled=false;                // Use default .log path when filename is empty
  std::string json_filename;             // Explicit path enables JSON Lines output
  bool jsonEnabled=false;                // Use default .jsonl path when json_filename is empty
};

class Logger{
public:
  explicit Logger(const Config &config=Config{});
  ~Logger();
  Logger(const Logger &)=delete;
  Logger &operator=(const Logger &)=delete;

  // Setup/reconfiguration starts a new history and run ID.
  void configure(const Config &config);
  void log(Level level,const std::string &text,const std::string &source="");
  void trace(const std::string &s){log(Level::Trace,s);}
  void debug(const std::string &s){log(Level::Debug,s);}
  void info(const std::string &s){log(Level::Info,s);}
  void warn(const std::string &s){log(Level::Warn,s);}
  void error(const std::string &s){log(Level::Error,s);}
  void critical(const std::string &s){log(Level::Critical,s);}
  Response get(const Request &request) const;
  void flush();
private:
  class Impl;
  std::unique_ptr<Impl> impl;
};

Logger &defaultLogger();
void configure(const Config &config);
void log(Level level,const std::string &text,const std::string &source="");
void trace(const std::string &text);
void debug(const std::string &text);
void info(const std::string &text);
void warn(const std::string &text);
void error(const std::string &text);
void critical(const std::string &text);
void flush();

} // namespace amjLog
