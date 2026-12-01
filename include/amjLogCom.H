#pragma once

#include "amjLog.H"
#include <cstring>
#include <type_traits>
#include <amjCom/amjCom.H>
#include <chrono>
#include <functional>
#include <memory>

namespace amjLogCom {

// Recognizes our reserved 'L' packet family without changing the packet.
bool isLogPacket(amjCom::Packet &packet);

class Server{
public:
  explicit Server(amjLog::Logger &logger=amjLog::defaultLogger());
  // Returns true for a handled logging packet, false for other packet families.
  // Leaves input bytes and cursor unchanged. Throws on send failure/invalid data.
  bool receive(amjCom::Session session,amjCom::Packet &packet);
private:
  amjLog::Logger &logger; // Must outlive this adapter
};

class Client{
public:
  using Receiver=std::function<void(const amjLog::Response &)>;
  explicit Client(Receiver receiver={});
  ~Client();
  Client(const Client &)=delete;
  Client &operator=(const Client &)=delete;

  // Changing endpoint starts a new reader. Shared ownership keeps it alive.
  void setEndpoint(std::shared_ptr<amjCom::Endpoint> endpoint);
  void status(amjCom::Status status); // Forward connection lifecycle events
  void setReceiver(Receiver receiver);
  void setBatchSize(uint32_t count);
  void setTimeout(std::chrono::milliseconds timeout);
  bool poll();                       // False if disconnected/pending/send failed
  bool receive(amjCom::Packet &packet);
  bool moreAvailable() const;
  void reset();                      // Request recent history again
private:
  class Impl;
  std::unique_ptr<Impl> impl;
};

} // namespace amjLogCom
