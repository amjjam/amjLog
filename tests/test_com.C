#include "amjLogCom.H"
#include <cassert>
#include <iostream>
#include <thread>

using namespace amjLogCom;
struct Endpoint:amjCom::Endpoint{
  std::vector<amjCom::Packet> sent;
  bool fail=false;
  bool send(amjCom::Packet &p) override{if(fail) return false; sent.push_back(p); return true;}
};
struct Session:amjCom::_Session{
  std::vector<amjCom::Packet> sent;
  bool send(amjCom::Packet &p) override{sent.push_back(p); return true;}
  void start(std::function<void(amjCom::Session,amjCom::Packet &)>,
             std::function<void(amjCom::Session,amjCom::Status)>) override{}
};
int main(){
  amjLog::Config config;
  config.console=false;
  amjLog::Logger logger(config);
  Server server(logger);
  auto endpoint=std::make_shared<Endpoint>();
  auto session=std::make_shared<Session>();
  std::vector<amjLog::Response> delivered;
  bool reject=false;
  Client client([&](const auto &r){if(reject) throw std::runtime_error("delivery failed"); delivered.push_back(r);});
  client.setEndpoint(endpoint);
  assert(!client.poll());
  client.status(amjCom::Status(amjCom::Connected));
  auto exchange=[&]{
    assert(client.poll());
    auto p=endpoint->sent.back(); p.begin();
    assert(server.receive(session,p) && p.pos()==0);
    auto reply=session->sent.back(); reply.begin();
    assert(client.receive(reply) && reply.pos()==0);
    return reply;
  };
  logger.info("first");
  auto reply=exchange();
  assert(delivered.size()==1 && delivered.back().entries[0].text=="first");
  client.receive(reply);
  assert(delivered.size()==1); // Duplicate rejected
  exchange();
  assert(delivered.back().entries.empty());

  amjCom::Packet unrelated;
  amjCom::write(unrelated,char('U')); unrelated.begin();
  assert(!server.receive(session,unrelated) && unrelated.pos()==0 && unrelated.size()==1);
  assert(!client.receive(unrelated) && unrelated.pos()==0);
  amjCom::Packet bad;
  amjCom::write(bad,char('L')); bad.begin();
  bool threw=false;
  try{server.receive(session,bad);}catch(const std::runtime_error &){threw=true;}
  assert(threw && bad.pos()==0);

  logger.info("after reconnect");
  client.status(amjCom::Status(amjCom::Disconnected));
  assert(!client.poll());
  client.status(amjCom::Status(amjCom::Connected));
  exchange();
  assert(delivered.back().entries.size()==1 && delivered.back().entries[0].sequence==2);

  client.setTimeout(std::chrono::milliseconds(1));
  assert(client.poll());
  auto stale=endpoint->sent.back(); stale.begin();
  server.receive(session,stale);
  auto staleReply=session->sent.back(); staleReply.begin();
  std::this_thread::sleep_for(std::chrono::milliseconds(3));
  assert(client.poll());
  const auto count=delivered.size();
  client.receive(staleReply);
  assert(delivered.size()==count);
  auto current=endpoint->sent.back(); current.begin();
  server.receive(session,current);
  auto currentReply=session->sent.back(); currentReply.begin();
  client.receive(currentReply);
  assert(delivered.size()==count+1);

  endpoint->fail=true;
  assert(!client.poll());
  endpoint->fail=false;
  logger.info("retry callback");
  reject=true;
  threw=false;
  try{exchange();}catch(const std::runtime_error &){threw=true;}
  assert(threw);
  reject=false;
  exchange();
  assert(delivered.back().entries.back().text=="retry callback");

  logger.configure(config);
  logger.info("new run");
  exchange();
  assert(delivered.back().entries[0].sequence==1);
  assert(delivered.back().entries[0].text=="new run");
  // Every truncated prefix of a valid response must fail safely.
  auto valid=session->sent.back();
  for(size_t n=1;n<valid.size();++n){
    amjCom::Packet truncated;
    truncated.write(valid.data(),n); truncated.begin();
    threw=false;
    try{client.receive(truncated);}catch(const std::runtime_error &){threw=true;}
    assert(threw);
  }
  std::cout<<"Transport tests passed: routing, cursors, reconnect, stale replies, retry, malformed packets\n";
}
