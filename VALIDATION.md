# Validation

## JSON Lines update

`make test` passed on Debian 13 with GCC 14 and C++17. The core tests
exercise JSON Lines by itself and alongside plain text, default and explicit
paths, escaping, UTF-8, severity filtering, appending after reconfiguration,
and rotation. Python's JSON parser also verified each record in the active
and rotated test files. The transport and Qt tests were not rerun for this
update.

## Previous validation

Built and tested on Ubuntu 24.04, GCC with C++17, bundled spdlog 1.15.3,
and Qt 6.4.2 (offscreen platform).

Passed:

- Core: severity filtering, empty input, independent cursors, history overflow,
  initial tail selection, invalid future cursor, restart/run ID, message and
  byte limits, long-entry truncation, concurrent writers, rotating files.
- Transport: generic Endpoint and Session test doubles using the supplied real
  amjCom::Packet implementation; logging/nonlogging dispatch, packet cursor
  preservation, independent response decoding, reconnect, timeout, failed send,
  stale/duplicate replies, delivery callback failure/retry, restart, and every
  truncated prefix of a valid response.
- Qt: compilation and moc; bounded history, collapsed duplicates, empty input,
  long text not enlarging the window, use of available status-bar width,
  local worker-thread delivery, and remote response delivery from a worker
  through the generic server/client adapters to the widget.
- ldd on the core test executable shows no Qt, spdlog or fmt shared library.

For testing, the uploaded generic amjCom.H was copied into a temporary include
folder. Only its obsolete amjPacket.H include and legacy amjComEndpoint class
were removed, and explicit standard includes were added. The generic Packet,
Endpoint, Session and Client definitions were preserved. amjCom.C was compiled
with its include path adjusted to that copy; no Packet implementation logic
was changed. No TCP implementation was compiled or linked.

This package has not been run inside the complete DataStreamer application or
across a live network connection. Integration instructions cover the callback
hooks and the coordinated change to the U status-response format.
