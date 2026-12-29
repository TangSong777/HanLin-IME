set(RIME_SOURCE_DIR ${PROJECT_SOURCE_DIR})

# work around CMake build issues on macOS
set(rime_plugin_boilerplate_src "plugin.cc")

set(plugins_module_src "plugins_module.cc")

unset(plugins_objs)
unset(plugins_deps)
unset(plugins_modules)

if(ENABLE_EXTERNAL_PLUGINS)
  add_library(rime-plugins-objs OBJECT ${plugins_module_src})
  if(BUILD_SHARED_LIBS)
    set_target_properties(rime-plugins-objs
      PROPERTIES
      POSITION_INDEPENDENT_CODE ON)
  endif()

  set(plugins_objs ${plugins_objs} $<TARGET_OBJECTS:rime-plugins-objs>)
  set(plugins_modules ${plugins_modules} "plugins")
endif()

if(DEFINED ENV{RIME_PLUGINS})
  set(plugins $ENV{RIME_PLUGINS})
  message(STATUS "Prescribed plugins: ${plugins}")
  if(NOT "${plugins}" STREQUAL "")
    string(REGEX REPLACE "@[^ ]*" "" plugins ${plugins})
    string(REGEX REPLACE "[^ ]*/(librime-)?" "" plugins ${plugins})
    string(REPLACE " " ";" plugins ${plugins})
  endif()
else()
  file(GLOB plugin_files "*")
  foreach(file ${plugin_files})
    if(IS_DIRECTORY ${file})
      message(STATUS "Found plugin: ${file}")
      set(plugins ${plugins} ${file})
    endif()
  endforeach(file)
endif()

foreach(plugin ${plugins})
  unset(plugin_name)
  unset(plugin_objs)
  unset(plugin_deps)
  unset(plugin_modules)
  add_subdirectory(${plugin})
  get_filename_component(plugin_dir "${plugin}" ABSOLUTE)
  if(plugin_name STREQUAL "rime-lua" AND EXISTS "${plugin_dir}/thirdparty/lua5.4/lua.h")
    # Empty translators finish on their first resume. Let Lua account for
    # their allocations instead of forcing a new GC step for every miss.
    # A stream that yielded can retain the whole native filter chain.
    set(lua_source_dir "${plugin_dir}/src")
    set(lua_gears "${lua_source_dir}/lua_gears.cc")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${lua_gears}")
    file(READ "${lua_gears}" lua_gears_code)
    set(lua_full_gc "LuaTranslation::~LuaTranslation\\(\\) \\{[ \t\r\n]+lua_->gc\\(\\);[ \t\r\n]+\\}")
    if(lua_gears_code MATCHES "${lua_full_gc}")
      set(lua_gc_step [=[LuaTranslation::~LuaTranslation() {
  f_.reset();
  if (!c_) return;
  lua_->to_state([](lua_State* state) {
    if (lua_gc(state, LUA_GCISRUNNING) > 0) {
      lua_gc(state, LUA_GCSTEP, 0);
    }
  });
}]=])
      string(REGEX REPLACE "${lua_full_gc}" "${lua_gc_step}"
        lua_gears_code "${lua_gears_code}")
      set(lua_gears_generated "${CMAKE_CURRENT_BINARY_DIR}/hanlin_lua_gears.cc")
      set(previous_lua_gears "")
      if(EXISTS "${lua_gears_generated}")
        file(READ "${lua_gears_generated}" previous_lua_gears)
      endif()
      if(NOT lua_gears_code STREQUAL previous_lua_gears)
        file(WRITE "${lua_gears_generated}" "${lua_gears_code}")
      endif()
      get_target_property(lua_sources rime-lua-objs SOURCES)
      list(FILTER lua_sources EXCLUDE REGEX "(^|/)lua_gears\\.cc$")
      set_property(TARGET rime-lua-objs PROPERTY SOURCES ${lua_sources} "${lua_gears_generated}")
      target_include_directories(rime-lua-objs PRIVATE "${lua_source_dir}")
    endif()
  endif()
  if(BUILD_MERGED_PLUGINS)
    set(plugins_objs ${plugins_objs} ${plugin_objs})
    list(REMOVE_ITEM plugin_deps ${rime_library})
    set(plugins_deps ${plugins_deps} ${plugin_deps})
    set(plugins_modules ${plugins_modules} ${plugin_modules})
  else()
    message(STATUS "Plugin ${plugin_name} provides modules: ${plugin_modules}")
    add_library(${plugin_name} ${rime_plugin_boilerplate_src} ${plugin_objs})
    target_link_libraries(${plugin_name} ${plugin_deps})
    set_target_properties(${plugin_name}
      PROPERTIES
      LIBRARY_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/lib/${RIME_PLUGINS_DIR}
      RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin/${RIME_PLUGINS_DIR})
    if(XCODE_VERSION)
      set_target_properties(${plugin_name} PROPERTIES INSTALL_NAME_DIR "@rpath")
    endif(XCODE_VERSION)
    install(TARGETS ${plugin_name} DESTINATION ${CMAKE_INSTALL_FULL_LIBDIR}/${RIME_PLUGINS_DIR})
  endif()
endforeach(plugin)

set(rime_plugins_objs ${plugins_objs} PARENT_SCOPE)
set(rime_plugins_deps ${plugins_deps} PARENT_SCOPE)
set(rime_plugins_modules ${plugins_modules} PARENT_SCOPE)
