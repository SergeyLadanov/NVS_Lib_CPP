if(NOT TARGET tinylog)
    if(NOT COMMAND CPMAddPackage)
        include("${CMAKE_CURRENT_LIST_DIR}/get_cpm.cmake")
    endif()
    CPMAddPackage(
        NAME tinylog
        VERSION 0.1.0
        URL "https://github.com/embeddteam/Tinylog_Pkg_Cpp/releases/download/v0.1.0/TinyLog_v0.1.0.zip"
        URL_HASH SHA256=817c1c75e3bc2653e09820b5f0fb9b249bb9a15241eae9e26d5ab085d706a06c
    )
endif()
