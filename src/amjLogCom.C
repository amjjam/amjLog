#include "amjLogCom.H"

#include <algorithm>
#include <mutex>
#include <stdexcept>

namespace amjLogCom {
namespace {
constexpr uint8_t version=1,requestKind=1,responseKind=2;

void require(amjCom::Packet &p,size_t n){
  if(p.pos()<0 || size_t(p.pos())>p.size() || n>p.size()-size_t(p.pos()))
    throw std::runtime_error("Truncated amjLog packet");
}
template<typename T> T readValue(amjCom::Packet &p){
  require(p,sizeof(T));
  T v;
  amjCom::read(p,v);
  return v;
}
std::string readString(amjCom::Packet &p,size_t max){
  auto n=readValue<uint32_t>(p);
  if(n>max) throw std::runtime_error("Oversized amjLog string");
  require(p,n);
  if(!n) return {};
  auto ptr=p.read(n);
  return std::string(reinterpret_cast<const char *>(ptr),n);
}
void end(amjCom::Packet &p){
  if(size_t(p.pos())!=p.size()) throw std::runtime_error("Trailing amjLog packet data");
}
void header(amjCom::Packet &p,uint8_t kind,uint64_t id){
  amjCom::write(p,char('L'));
  amjCom::write(p,version);
  amjCom::write(p,kind);
  amjCom::write(p,id);
}
uint64_t readHeader(amjCom::Packet &p,uint8_t kind){
  if(readValue<char>(p)!='L' || readValue<uint8_t>(p)!=version ||
     readValue<uint8_t>(p)!=kind)
    throw std::runtime_error("Unsupported amjLog packet header");
  return readValue<uint64_t>(p);
}
void writeResponse(amjCom::Packet &p,const amjLog::Response &r){
  using amjCom::write;
  write(p,r.run_id);
  write(p,r.last_sequence);
  write(p,uint8_t(r.more_available));
  write(p,uint8_t(r.history_lost));
  write(p,uint32_t(r.entries.size()));
  for(const auto &e:r.entries){
    write(p,e.sequence);
    write(p,e.time_us);
    write(p,static_cast<uint8_t>(e.level));
    write(p,e.source);
    write(p,e.text);
  }
}
amjLog::Response readResponse(amjCom::Packet &p){
  amjLog::Response r;
  r.run_id=readString(p,64);
  if(r.run_id.empty()) throw std::runtime_error("Missing amjLog run ID");
  r.last_sequence=readValue<uint64_t>(p);
  const auto more=readValue<uint8_t>(p),lost=readValue<uint8_t>(p);
  if(more>1 || lost>1) throw std::runtime_error("Invalid amjLog flags");
  r.more_available=more;
  r.history_lost=lost;
  auto count=readValue<uint32_t>(p);
  if(count>amjLog::MaxBatchMessages) throw std::runtime_error("Oversized amjLog batch");
  for(uint32_t i=0;i<count;++i){
    amjLog::Entry e;
    e.sequence=readValue<uint64_t>(p);
    e.time_us=readValue<int64_t>(p);
    auto level=readValue<uint8_t>(p);
    if(level>=static_cast<uint8_t>(amjLog::Level::Off))
      throw std::runtime_error("Invalid amjLog severity");
    e.level=static_cast<amjLog::Level>(level);
    e.source=readString(p,256);
    e.text=readString(p,amjLog::MaxEntryBytes-25-e.source.size());
    if(!e.sequence || (!r.entries.empty() && e.sequence!=r.entries.back().sequence+1))
      throw std::runtime_error("Invalid amjLog sequence order");
    r.entries.push_back(std::move(e));
  }
  if((!r.entries.empty() && r.last_sequence!=r.entries.back().sequence) ||
     (r.entries.empty() && r.more_available))
    throw std::runtime_error("Invalid amjLog cursor");
  end(p);
  return r;
}
} // namespace

bool isLogPacket(amjCom::Packet &p){
  return p.pos()>=0 && size_t(p.pos())<p.size() && p.data()[p.pos()]=='L';
}

Server::Server(amjLog::Logger &l):logger(l){}
bool Server::receive(amjCom::Session session,amjCom::Packet &packet){
  if(!isLogPacket(packet)) return false;
  if(packet.size()>256) throw std::runtime_error("Oversized amjLog request");
  auto p=packet;
  auto id=readHeader(p,requestKind);
  amjLog::Request r;
  r.run_id=readString(p,64);
  r.after_sequence=readValue<uint64_t>(p);
  r.max_messages=readValue<uint32_t>(p);
  end(p);
  const auto response=logger.get(r);
  amjCom::Packet out;
  header(out,responseKind,id);
  writeResponse(out,response);
  if(!session || !session->send(out))
    throw std::runtime_error("Cannot send amjLog response");
  return true;
}

class Client::Impl{
public:
  mutable std::mutex mutex;
  std::mutex delivery;
  std::shared_ptr<amjCom::Endpoint> endpoint;
  Receiver receiver;
  amjLog::Request cursor;
  uint64_t serial=0,pending=0;
  bool connected=false,more=false,delivering=false;
  std::chrono::milliseconds timeout{5000};
  std::chrono::steady_clock::time_point sent;
};

Client::Client(Receiver r):impl(new Impl){impl->receiver=std::move(r);}
Client::~Client()=default;
void Client::setEndpoint(std::shared_ptr<amjCom::Endpoint> endpoint){
  std::lock_guard<std::mutex> lock(impl->mutex);
  impl->endpoint=std::move(endpoint);
  impl->cursor.run_id.clear();
  impl->cursor.after_sequence=0;
  impl->pending=0;
  impl->connected=false;
  impl->more=false;
}
void Client::status(amjCom::Status s){
  std::lock_guard<std::mutex> lock(impl->mutex);
  const bool connected=s.state()==amjCom::Connected;
  if(!connected || !impl->connected) impl->pending=0;
  impl->connected=connected;
  if(!connected) impl->more=false;
}
void Client::setReceiver(Receiver r){
  std::lock_guard<std::mutex> lock(impl->mutex);
  impl->receiver=std::move(r);
}
void Client::setBatchSize(uint32_t n){
  std::lock_guard<std::mutex> lock(impl->mutex);
  impl->cursor.max_messages=std::clamp<uint32_t>(n,1,amjLog::MaxBatchMessages);
}
void Client::setTimeout(std::chrono::milliseconds t){
  if(t.count()<1) throw std::invalid_argument("amjLog timeout must be positive");
  std::lock_guard<std::mutex> lock(impl->mutex);
  impl->timeout=t;
}
void Client::reset(){
  std::lock_guard<std::mutex> lock(impl->mutex);
  impl->cursor.run_id.clear();
  impl->cursor.after_sequence=0;
  impl->pending=0;
  impl->more=false;
}
bool Client::moreAvailable() const{
  std::lock_guard<std::mutex> lock(impl->mutex);
  return impl->more;
}
bool Client::poll(){
  amjCom::Packet p;
  std::shared_ptr<amjCom::Endpoint> endpoint;
  uint64_t id;
  {
    std::lock_guard<std::mutex> lock(impl->mutex);
    const auto now=std::chrono::steady_clock::now();
    if(!impl->connected || !impl->endpoint || impl->delivering) return false;
    if(impl->pending && now-impl->sent<impl->timeout) return false;
    id=++impl->serial;
    impl->pending=id;
    impl->sent=now;
    endpoint=impl->endpoint;
    header(p,requestKind,id);
    amjCom::write(p,impl->cursor.run_id);
    amjCom::write(p,impl->cursor.after_sequence);
    amjCom::write(p,impl->cursor.max_messages);
  }
  // Never hold the state mutex during transport or application callbacks.
  bool ok=false;
  try{ok=endpoint->send(p);}
  catch(...){
    std::lock_guard<std::mutex> lock(impl->mutex);
    if(impl->pending==id) impl->pending=0;
    throw;
  }
  if(!ok){
    std::lock_guard<std::mutex> lock(impl->mutex);
    if(impl->pending==id) impl->pending=0;
  }
  return ok;
}
bool Client::receive(amjCom::Packet &packet){
  if(!isLogPacket(packet)) return false;
  if(packet.size()>amjLog::MaxBatchBytes) throw std::runtime_error("Oversized amjLog response");
  auto p=packet;
  const auto id=readHeader(p,responseKind);
  auto response=readResponse(p);
  std::lock_guard<std::mutex> delivery(impl->delivery);
  Receiver receiver;
  {
    std::lock_guard<std::mutex> lock(impl->mutex);
    if(!impl->pending || id!=impl->pending) return true; // Late/duplicate reply
    const auto &cursor=impl->cursor;
    if(response.run_id==cursor.run_id && !response.history_lost){
      if((response.entries.empty() && response.last_sequence!=cursor.after_sequence) ||
         (!response.entries.empty() && response.entries.front().sequence!=cursor.after_sequence+1))
        throw std::runtime_error("Noncontiguous amjLog response");
    }
    receiver=impl->receiver;
    impl->delivering=true;
  }
  try{if(receiver) receiver(response);}
  catch(...){
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->delivering=false;
    if(impl->pending==id) impl->pending=0;
    throw; // Do not advance cursor when delivery failed
  }
  {
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->delivering=false;
    if(impl->pending==id){
      impl->cursor.run_id=response.run_id;
      impl->cursor.after_sequence=response.last_sequence;
      impl->more=response.more_available;
      impl->pending=0;
    }
  }
  return true;
}

} // namespace amjLogCom
