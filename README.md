# amjLog

C++17 logging with private, bundled spdlog 1.15.3; a bounded, thread-safe
history; sequence-based pull over the generic amjCom API; and a Qt 6 widget.

## Components

- `amjLog.H` / `libamjLog.so`: ordinary C++ logging, console/file sinks and history.
- `amjLogCom.H` / `libamjLogCom.so`: generic Endpoint/Session request-response transport.
- `amjQLog.H` / `libamjQLog.so`: the `amjQLog` QWidget class, replacing Messages.

No application includes spdlog/fmt headers or links their libraries. Their
headers and license are bundled under third_party and compiled only into
amjLog.C. The installed public headers contain no spdlog or Qt dependencies
except amjQLog.H itself. There is no TCP-specific code or include in amjLogCom.
The Qt library does not depend on amjWidgets or amjQCom.

## How messages reach a remote GUI

The logger stores messages; the server adapter answers requests for them.
For example, FringeTracker produces messages in `tracker.C`, and
FringeTrackerGUI displays them in an `amjQLog` widget.

| Piece | Role |
| --- | --- |
| `amjLog::Logger` in FringeTracker | Filters messages by severity, retains a bounded in-memory history, and writes to enabled console/file outputs. |
| `amjLogCom::Server` in FringeTracker | Reads log requests, retrieves entries from its logger, and replies over the requesting amjCom session. It does not store a separate history or create a listening server. |
| Existing amjCom connection | Carries log requests and responses alongside the application's other packets, using `amjCom::Packet`. |
| `amjLogCom::Client` in the GUI | Tracks the remote run ID and sequence position, requests batches, and delivers received entries. The widget contains this adapter. |
| `amjQLog` in FringeTrackerGUI | Owns the polling timer and displays received entries, with its own bounded display history. |

A message travels through these steps:

1. `tracker.C` calls `amjLog::info("Starting fringe tracker")`. The default
   logger records the accepted message in memory and writes it to any enabled
   console/file outputs. The call does not send a network message.
2. The GUI widget's timer asks its client adapter to poll. The request identifies
   the remote run and the last sequence number successfully received.
3. The existing server receive callback passes the packet to
   `logServer.receive(s,p)` before reading its command byte. The adapter
   recognizes the logging command `'L'`, reads the logger's history, and sends
   a bounded response to that requesting session.
4. The GUI receive callback passes the response to `logDisplay->receive(p)`.
   The client adapter delivers the entries to the widget and advances its
   sequence position after successful delivery.
5. Later polls request newer entries. If a response indicates more entries
   remain, the widget schedules another batch with a rate limit.

`amjLogCom::Server logServer;` serves `amjLog::defaultLogger()`, which is also
used by the free functions `amjLog::info()`, `warn()`, and `error()`. When using
an independent logger, pass that same logger to the adapter and write messages
to it:

```cpp
amjLog::Logger logger(config);
amjLogCom::Server logServer(logger);
logger.info("Starting fringe tracker");
```

Each GUI maintains its own sequence position. Reading messages does not remove
them and does not affect other GUIs. The server keeps no per-GUI cursor and
replies only to the session that requested the messages.

The history is bounded by message count and encoded bytes. Old entries are
removed when either limit is exceeded; restarting or reconfiguring the logger
starts a new history and run ID. A new GUI initially receives recent history
(100 messages requested by default, subject to the batch byte limit). A GUI
that falls behind can lose overwritten messages; the response reports that
history was lost. This is not an unlimited or durable message queue.

Log files are independent of this exchange: polling reads the in-memory
history, never the files. Remote display works with file logging disabled,
and rotating a file does not change the polling cursor. Likewise,
`logDisplay->add("Local GUI text")` adds display text only; it does not send
that text to FringeTracker or record it in FringeTracker's logger.

To connect these pieces, use the server and Qt integration examples below:
attach the widget to the existing communicator with
`setCommunicator(communicator,1000)`, forward connection status to
`pushStatus(status)`, and route incoming packets through the logging adapters
before ordinary command handling. The interval is in milliseconds. No separate
logging connection or push subscription is needed.

## Build

Core only (requires a C++17 compiler and make):

```sh
make
make test
make install prefix=/your/prefix
```

With communication (requires your current generic amjCom headers and library):

```sh
make COM=1 AMJCOM_PREFIX=/your/amjCom/prefix
make test-com AMJCOM_PREFIX=/your/amjCom/prefix
make install COM=1 AMJCOM_PREFIX=/your/amjCom/prefix prefix=/your/prefix
```

With Qt 6 (also requires Qt development tools, pkg-config and qmake6):

```sh
make QT=1 AMJCOM_PREFIX=/your/amjCom/prefix
make test-qt AMJCOM_PREFIX=/your/amjCom/prefix
make install QT=1 AMJCOM_PREFIX=/your/amjCom/prefix prefix=/your/prefix
```

`AMJCOM_PREFIX/include/amjCom/amjCom.H` is the expected layout. Override
`COM_CPPFLAGS` and `COM_LDLIBS` if needed. Override `MOC` for other Qt layouts.
`amjQLog.pro` is provided for Qt Creator; build the core and transport with
make first. `examples/widget.pro` builds the local-input GUI example.

Application link examples:

```sh
g++ -std=c++17 -Iinclude examples/local.C -Lbuild -lamjLog -pthread -o local-example
# Communication applications: -lamjLogCom -lamjLog -lamjCom -pthread
# Qt applications: -lamjQLog -lamjLogCom -lamjLog -lamjCom, then Qt libraries
```

The supplied amjCom.H still includes obsolete amjPacket.H and declares the old
amjComEndpoint. This package never uses those. If cleaning up that header,
remove the obsolete include/class and explicitly include <vector>, <cstdint>,
<cstring>, and <type_traits> for its generic Packet definitions. User source
files have not been modified by this package.

## Logging

```cpp
#include <amjLog.H>

amjLog::Config config;
config.source="DataStreamer";
config.application="DataStreamer";  // Default log filename stem
config.fileEnabled=true;            // Enable DataStreamer.log
config.jsonEnabled=true;            // Enable DataStreamer.jsonl
amjLog::configure(config);           // Before starting worker threads

amjLog::info("Starting streamer");
amjLog::warn("Input queue is empty");
amjLog::error("Cannot open "+filename);
amjLog::log(amjLog::Level::Debug,"Detailed diagnostic","reader");
```

Defaults: info threshold, stderr output, 1,000 retained entries, 1 MiB encoded
history, and file output disabled. When enabled, files rotate at 5 MiB
with three backups.
Empty text is ignored. Repeated events stay separate in the core history.
A log entry in memory is capped at 8 KiB including its fields; oversized text
or source is truncated with a marker. File and console outputs receive the
full message. The byte budget measures encoded content, not container/allocator overhead.
History byte budget must be at least 8 KiB and history count must be positive.

Severity values are Trace, Debug, Info, Warn, Error, Critical, Off. Critical
logs a message; it does not terminate the program. Logging is synchronous;
console/disk output can block. No network work happens in a log call. Warning
and higher messages flush output; call flush() for lower-level output when
needed. Sink/file errors throw exceptions; configure and logging callers may
catch std::exception according to the application's error policy.

The process-wide default logger is convenient, but `amjLog::Logger(config)`
creates an independent logger/history. Server accepts either one. configure()
starts a new history and run ID, even on an existing Logger. All core methods
are serialized by a mutex, so concurrent writers and readers are supported.

## Log file locations

Plain text and JSON Lines file outputs can be enabled independently or together.

| Format | Enable the default path | Default filename | Explicit path |
| --- | --- | --- | --- |
| Plain text | `fileEnabled=true` | `<application>.log` | `filename` |
| JSON Lines | `jsonEnabled=true` | `<application>.jsonl` | `json_filename` |

Default files go in `$XDG_STATE_HOME/amjLog/` when `XDG_STATE_HOME` is a nonempty
absolute path, and otherwise in `$HOME/.local/state/amjLog/`. Configuration
throws an exception if a default path is requested without a usable base
directory. Parent directories are created when configuring the logger.

`application` is a filename stem, separate from `source`, which labels log
messages. For default file output it must be nonempty, must not be `.` or
`..`, and must not contain `/` or a null character.

A nonempty explicit path enables its format and takes precedence over its
default location, even with the corresponding flag set to false.

```cpp
config.filename="logs/streamer.log"; // Relative to the working directory
config.json_filename="logs/streamer.jsonl";
```

Explicit paths are used as supplied without shell expansion. Directory
creation and file-open failures propagate as exceptions. Give the two
outputs and their rotated backups separate paths.

To disable a format, set its flag to false and clear its explicit path.
`file_bytes` and `file_backups` apply independently to each enabled file.
Rotation inserts the backup number before the extension, for example
`streamer.1.log` and `streamer.1.jsonl`.

Each line contains one JSON object for one message. The fields are
`time_us` (Unix epoch microseconds), `level` (lowercase severity), `source`,
and `text`. Strings preserve valid UTF-8 and escape JSON control characters.
Malformed UTF-8 bytes are represented by U+FFFD. Parse the file one line at a
time. When the logger reopens a file, new records are appended.

The JSON configuration members change the layout of `Config`.
Clean-rebuild and reinstall amjLog, then rebuild dependent libraries and
applications against the updated header. See README.build for build commands.

## Server integration

Reserve leading byte 'L' for logging. Give the adapter the packet BEFORE reading
its command byte. It leaves the caller's bytes and read position untouched,
including when it handles logging. Keep the Logger alive longer than Server.

```cpp
#include <amjLogCom.H>

amjLogCom::Server logServer;

void server_session_receive(amjCom::Session s,amjCom::Packet &p){
  try{
    if(logServer.receive(s,p)) return;
  }
  catch(const std::exception &e){
    // Report locally; do not feed transport errors back to the same connection.
    std::cerr<<"Log request: "<<e.what()<<'\n';
    return;
  }

  if(p.pos()<0 || size_t(p.pos())>=p.size()) return;
  char c=p.read(1)[0];
  if(c=='U'){
    p.clear();
    write(p,c);
    write(p,uint32_t(100));
    s->send(p);
  }
  else if(c=='R'){
    // Existing filename/cadence handling remains here.
  }
}
```

Remove the old get_message() field from BOTH the server and GUI 'U' protocol
when switching over. set_message() can initially call amjLog::info().
Existing U/R packet decoding and their validation are outside this package.

## Non-Qt client / central collector

```cpp
amjLogCom::Client logs([](const amjLog::Response &r){
  if(r.history_lost) std::cerr<<"Some history was overwritten\n";
  for(const auto &e:r.entries)
    std::cout<<r.run_id<<' '<<e.sequence<<' '<<e.source<<": "<<e.text<<'\n';
});
logs.setEndpoint(communicator); // shared_ptr<amjCom::_Client> or other Endpoint
```

Forward every status callback to logs.status(status). Call logs.poll() from
your existing timer, normally once a second. Route packets first through
logs.receive(p), then handle other responses if it returns false. Catch
std::exception at callback boundaries. The adapter does not replace existing
communicator callbacks, create connections, or select an underlying protocol.
An already-connected communicator needs an initial Connected status forwarded.

poll() returns false when disconnected, a request is pending, or send returns
false. The default request timeout is five seconds; later polls retry with a
new request ID. Duplicate/late responses are ignored. A disconnect clears the
pending request but preserves the cursor. Changing endpoint resets the cursor.
Calls are thread-safe; delivery callbacks are serialized and execute on the
thread calling receive(). Do not recursively call receive() in a delivery
callback. Stop external callbacks before destroying an adapter.

The cursor advances after the delivery callback returns successfully. A
throwing callback leaves it unchanged, so retry may repeat any entries the
callback processed before throwing. A durable collector should deduplicate
by producer identity, run ID and sequence, and flush its own output before
returning if it requires durable acknowledgement. This is a bounded replay
protocol, not guaranteed durable delivery. Offline periods longer than the
history can lose messages. Initial attachment intentionally retrieves only
the latest requested number (100 by default), not an entire file archive.

moreAvailable() indicates backlog. Poll again promptly with a rate limit if
needed; no transport thread or busy loop is created internally.

## Qt integration

```cpp
auto *logDisplay=new amjQLog(this);
ui->statusbar->addWidget(logDisplay,1);
logDisplay->add("Local text, with no remote logger");
logDisplay->addAt(QDateTime::currentDateTime(),"Another local message");

logDisplay->setCommunicator(communicator,1000);
```

Forward the communicator's status callback to `logDisplay->pushStatus(status)`.
Route its received packets through `logDisplay->receive(p)` before normal GUI
packet processing. Create/set the widget and communicator before starting
callbacks. For a communicator already connected, forward Connected explicitly.
Disconnect the old communicator's callbacks before replacing it; likewise stop
callbacks before destroying the widget. The widget does not own or stop the
communicator, but its adapter keeps a shared reference to it.

receive(), pushStatus(), add(), addAt() and addEntry() queue to the widget's
thread when called from a worker. Other configuration and widget operations
belong on the GUI thread. Connect communicationError(QString) for local error
reporting. Callback send/receive exceptions do not escape the widget.

The widget owns its polling timer; interval <=0 disables regular polling for
applications that call poll() themselves. While catching up it schedules at
most one extra batch per 25 ms. No remote setup is required for local text.
Local additions only affect the display, never the core log or remote program.

The display keeps 100 rows by default. setMaximumMessages() changes this.
Consecutive identical text/source/severity entries collapse with a repetition
count and latest timestamp. Empty strings are ignored. Local text is capped
at 8,192 UTF-16 code units and source at 256. Click for a four-column history
(time, severity, source, message). The status text is painted with ellipsis;
it cannot expand the main window based on message length. Keep the explicit
stretch argument `addWidget(logDisplay,1)` so QStatusBar allocates free space.

## Displaying local and remote logs together

Attach the GUI process's logger once, on the GUI thread:

```cpp
messages->setLocalLogger(amjLog::defaultLogger());
messages->setCommunicator(client,1000); // Optional remote stream
```

Now `amjLog::info("Sending updated file list")` anywhere in the GUI process
appears in the widget on its next local poll. Configure that process's logger
before attaching it, for example with `config.source="DataStreamerGUI"`.
The remote process should use its own source, such as `DataStreamer`, so the
history's Source column distinguishes the messages.

Local and remote readers use independent run IDs, sequence positions, and
timers. Local polling continues while the remote connection is disconnected
or replaced. Both streams feed the same bounded display, in arrival order;
they are not globally sorted by timestamps. Neither stream is written back
to the local logger. Local display respects the logger's severity threshold.

`setLocalLogger(logger,intervalMs)` defaults to 1000 ms and immediately reads
recent history on attachment (up to 100 entries requested per batch).
Catch-up batches are bounded and spaced by 25 ms. A changed logger or run ID
starts a fresh recent-history read; repeated attachment of the same logger
preserves its cursor. Overwritten local history produces a display-only warning.
An interval <=0 disables the regular local timer; `poll()` reads both streams.
Remote and local catch-up timers remain available.

The widget does not own the local logger. Keep it alive until the widget is
destroyed or detach it on the GUI thread with
`messages->setLocalLogger(nullptr)`. Detachment stops the local timers and
leaves displayed messages intact. The default logger normally outlives the
application's widgets. Independent loggers require explicit lifetime care.

In DataStreamerGUI, replace calls to a helper that both logs and emits a
message signal with `amjLog::info(text)` (use `text.toStdString()` for QString).
Remove the old `signal_setMessage` forwarding connection and its unused
signal/helper declarations once all call sites have been converted. Keeping
that forwarding path would display the same message twice.
Keep `messages->add()` for intentional display-only text, including logging
connection errors; do not route those errors back through amjLog.

Rebuild and reinstall libamjQLog, then rebuild GUI applications using the new
header. No changes to amjLogCom or the wire protocol are required.

## Protocol and limits

- Native amjCom scalar/string encoding, version 1; homogeneous byte order and
  integer representation assumed, consistent with the supplied serializer.
- Request: 'L', uint8 version, uint8 kind=1, uint64 request ID, string run ID,
  uint64 after_sequence, uint32 max_messages.
- Response: 'L', uint8 version, uint8 kind=2, uint64 request ID, string run ID,
  uint64 last_sequence, uint8 more, uint8 history_lost, uint32 entry count.
- Entry: uint64 sequence, int64 Unix microseconds, uint8 level, string source,
  string text. Strings use uint32 byte length followed by bytes, no terminator.
- First request or changed run returns recent history, oldest first. For the
  same run, cursor behind retained history sets history_lost and resumes at
  the oldest retained entry. A future cursor also triggers resynchronization.
- Count is clamped to 1..1000. Total response <=64 KiB. If the byte cap splits
  initial history, subsequent requests continue through the remaining tail.
- Decoder checks bounds before every scalar/string access and limits lengths
  before allocation. Unknown versions, kinds and malformed 'L' packets throw.
- No per-reader server state; independent GUIs and collectors keep their cursors.

## Tests

`make test` covers filtering, independent readers, rollover, startup tail,
restart, count/byte caps, concurrent writers, file rotation, and JSON logging.
`make test-com` uses fake generic endpoints with the real amjCom::Packet,
covering routing, cursor preservation, reconnect, timeouts, failed sends,
late/duplicate responses, callback retry, restart and truncated packets.
`make test-qt` checks status-bar sizing, history limits, duplicate folding,
empty text, and worker-thread delivery using the offscreen Qt platform.
See VALIDATION.md for what was actually run for this release.
