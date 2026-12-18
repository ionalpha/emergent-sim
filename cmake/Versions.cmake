# Pinned versions of every external dependency. Change them here only.
#
# Downloads are checked against a SHA-256 and git dependencies against the commit their tag
# pointed to when it was pinned, so a re-tagged release or a swapped archive fails the build
# instead of changing what we compile. To move a pin, update the version, the hash or commit,
# and say why in the commit message.

# Godot editor (tools/bootstrap.cmake)
set(SIM_GODOT_VERSION      "4.8-stable")
set(SIM_GODOT_API_VERSION  "4.8")
set(SIM_GODOT_SHA256_WINDOWS "a7e86c1dcbf8a1846f5f26c3d35a2bdd222459b5fc74c52f13f4422941e38001")
set(SIM_GODOT_SHA256_LINUX   "df6cc1aa1dab73ae61bfe9607a4cbcd8e9d8312f1c2792bc7234c2c3bb3b8893")

# Slang compiler (tools/bootstrap.cmake)
set(SIM_SLANG_VERSION      "2026.24.1")
set(SIM_SLANG_SHA256_WINDOWS "ce59e80bc83f2d7356e77ee5bb91ba28fa22efed293c1215e1cf3ed99c2a4cd2")
set(SIM_SLANG_SHA256_LINUX   "57f3bcc1bea8453d0c1c6e760dcea1ade7c710c21d71da774fc78e2cb2de7800")

# Source dependencies (FetchContent, CMakeLists.txt)
set(SIM_GODOT_CPP_TAG      "10.0.1-stable")
set(SIM_GODOT_CPP_COMMIT   "7d69bf214ce5f4bd2a75ce9047f606bdd536e679")
set(SIM_JOLT_TAG           "v5.7.0")
set(SIM_JOLT_COMMIT        "cf16769bb0ede9c45d57d06068ff0689e9702f5c")
set(SIM_DOCTEST_TAG        "v2.5.3")
set(SIM_DOCTEST_COMMIT     "2d0a9359a60c51affe2a9bebb1be1dca47868151")

# Formatter. Output differs between major versions, so CI and the pre-push hook use this one.
set(SIM_CLANG_FORMAT_VERSION "20.1.8")

# PsychroLib (tools only: tools/humid generates sim/core/humid_tables.hpp from it; nothing in
# sim/ or the build links it). MIT licence, tag 2.5.0. Files are fetched by tools/bootstrap.cmake
# from the commit below and checked against these hashes.
set(SIM_PSYCHROLIB_TAG      "2.5.0")
set(SIM_PSYCHROLIB_COMMIT   "fca789d70d61aa4a4b5b6594d3e7299a7f4c86db")
set(SIM_PSYCHROLIB_PY_SHA256      "37e08506bdc2e652a77026e7107ece7eaabb1c40997b563b88fe2951385aefdf")
set(SIM_PSYCHROLIB_LICENSE_SHA256 "3372ab6db04ab898605cd8a4c47eee35e668d14ca05481f00107239be0e3b46e")
