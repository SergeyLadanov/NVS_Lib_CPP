cmake_minimum_required(VERSION 3.20)

# Название проекта
project(NVS_Test)

# Переменная с именем исполняемого файла
set(EXECUTABLE ${PROJECT_NAME})

# Язык C и C++
enable_language(CXX C)

# Файлы с исходым кодом
FILE(
    GLOB 
    Sources 
    "Core/Src/*.cpp"
    "Core/Src/*.c"
    )

# Директории с заголовочными файлами
set(
    Includes
    Core/Inc
)

# Добавление файлов исходного кода
add_executable(
    ${EXECUTABLE}
    ${Sources}
)

# Директории с *.h файлами
target_include_directories(${PROJECT_NAME} PRIVATE
    ${Includes}
)

include(Components/NVS_Lib/cmake/tinylog.cmake)
target_compile_features(${EXECUTABLE} PRIVATE cxx_std_23)
target_link_libraries(${EXECUTABLE} PRIVATE tinylog)

# Подключение инструментов для работы с модулями
include(common-tools.cmake)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME nvs_example COMMAND ${EXECUTABLE})
    add_executable(nvs_memory_tests tests/memory.cpp)
    target_link_libraries(nvs_memory_tests PRIVATE NVS::NVS)
    add_test(NAME nvs_memory COMMAND nvs_memory_tests)
endif()

# Флаги компиляции
add_compile_options(
    $<$<COMPILE_LANGUAGE:CXX>:
    -fno-rtti 
    -fno-exceptions 
    $<$<CONFIG:Debug>:
    -Og>
    $<$<CONFIG:Release>:
    -Os>> 
    $<$<COMPILE_LANGUAGE:C>:
    $<$<CONFIG:Debug>:
    -Og>
    $<$<CONFIG:Release>:
    -Os>>
)


if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message("Build for Linux")
endif ()


if (CMAKE_SYSTEM_NAME STREQUAL "Windows")
  message("Build for Windows")
endif ()
