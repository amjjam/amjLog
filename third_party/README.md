# Private dependency

spdlog 1.15.3, including its bundled fmt implementation.
Source: https://github.com/gabime/spdlog/releases/tag/v1.15.3

Only upstream include/ is vendored. Upstream headers are unmodified.
SPDLOG-LICENSE contains the spdlog MIT license; the bundled fmt headers include
their own MIT license notices. These headers are used only when compiling
src/amjLog.C and are not installed as public amjLog headers.
