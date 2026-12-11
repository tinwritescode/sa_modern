# Emscripten WebAssembly link & shell configuration (included by port/linux/CMakeLists.txt when EMSCRIPTEN is set).
set_target_properties(gta_sa PROPERTIES SUFFIX ".html")

target_link_options(gta_sa PRIVATE
  -sUSE_SDL=2
  -sMIN_WEBGL_VERSION=2
  -sMAX_WEBGL_VERSION=2
  -sFULL_ES2=1
  -sFULL_ES3=1
  -sASYNCIFY=1
  -sASYNCIFY_STACK_SIZE=262144
  -sALLOW_MEMORY_GROWTH=1
  -sINITIAL_MEMORY=268435456
  -sMAXIMUM_MEMORY=1073741824
  -sSTACK_SIZE=8388608
  -sNO_EXIT_RUNTIME=1
  -sFORCE_FILESYSTEM=1
  -sGL_ENABLE_GET_PROC_ADDRESS=1
  "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free','_SampWebOnWsOpen','_SampWebOnWsMessage','_SampWebOnWsClose','_SampWebSendChat','_SampWebDialogResponse','_SampWebOnArtworkData','_SampWebGetDebugState','_SampWebFireShot','_SampWebMoveLocal']"
  "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','HEAPU8','HEAPU32','HEAP32','FS','UTF8ToString']"
  "--shell-file=${ROOT}/port/web/shell.html"
)
set_property(TARGET gta_sa APPEND PROPERTY LINK_DEPENDS "${ROOT}/port/web/shell.html")
