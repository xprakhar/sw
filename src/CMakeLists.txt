add_library(weft greet.cxx)
add_library(weft::weft ALIAS weft)

target_include_directories(
  weft 
  PUBLIC
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_features(weft PUBLIC cxx_std_20)
set_target_properties(weft PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

if(NOT WEFT_SANITIZER)
  install(TARGETS weft EXPORT weftTargets)
  install(FILES "${PROJECT_SOURCE_DIR}/include/weft/greet.hxx"
                "${PROJECT_SOURCE_DIR}/include/weft/type_alias.hxx"
          DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/weft")
  install(FILES "${PROJECT_SOURCE_DIR}/include/weft/utils/cache_remap.hxx"
                "${PROJECT_SOURCE_DIR}/include/weft/utils/scope_guard.hxx"
          DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/weft/utils")
  install(FILES "${PROJECT_SOURCE_DIR}/include/weft/queue/umpmc_queue.hxx"
                "${PROJECT_SOURCE_DIR}/include/weft/queue/mpmc_queue.hxx"
          DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/weft/queue")
  install(FILES "${PROJECT_SOURCE_DIR}/include/weft/queue/detail/mpmc_queue_impl.hxx"
          DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/weft/queue/detail")
endif()
