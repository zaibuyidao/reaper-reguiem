# Only the native editor adapter requires C++20. Its SWELL bindings are
# resolved at runtime, independently of the Media Explorer platform layer.
add_library(requiem_midi_editors OBJECT midi_editors.cpp)
target_compile_features(requiem_midi_editors PRIVATE cxx_std_20)
target_include_directories(requiem_midi_editors SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../../vendor/reaper-sdk")
target_compile_definitions(requiem_midi_editors PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(requiem_midi_editors PROPERTIES POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(WIN32)
  target_sources(requiem_midi_editors PRIVATE native_midi_win64.cpp)
  target_compile_options(requiem_midi_editors PRIVATE /utf-8 /permissive- /EHsc)
else()
  target_sources(requiem_midi_editors PRIVATE native_midi_posix.cpp midi_windows_swell.cpp)
  if(APPLE)
    target_sources(requiem_midi_editors PRIVATE native_midi_macho.cpp)
    target_link_libraries(requiem PRIVATE objc)
  else()
    target_sources(requiem_midi_editors PRIVATE native_midi_elf.cpp)
  endif()
endif()
target_link_libraries(requiem PRIVATE requiem_midi_editors)
