set(PLATFORM_SOURCES
    android_bridge.cpp
    platform_factory.cpp
    platform_headless.cpp
    platform_headless.hpp
)

if(WIN32)
    list(APPEND PLATFORM_SOURCES platform_win32.cpp)
elseif(ANDROID)
    list(APPEND PLATFORM_SOURCES platform_android.cpp)
    if(DEFINED ANDROID_NDK AND EXISTS "${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
        list(APPEND PLATFORM_SOURCES "${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
        set_source_files_properties(
            "${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c"
            PROPERTIES COMPILE_OPTIONS "-w"
        )
    endif()
endif()

add_library(matrix_platform STATIC ${PLATFORM_SOURCES})
add_library(Matrix::Platform ALIAS matrix_platform)

target_include_directories(matrix_platform
    PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
)

target_link_libraries(matrix_platform
    PUBLIC
        matrix_core
        matrix_input
        matrix_build_options
)

if(WIN32)
    target_link_libraries(matrix_platform
        PRIVATE
            user32
            gdi32
            dwmapi
    )
elseif(ANDROID)
    if(DEFINED ANDROID_NDK AND EXISTS "${ANDROID_NDK}/sources/android/native_app_glue")
        target_include_directories(matrix_platform
            PUBLIC
                "${ANDROID_NDK}/sources/android/native_app_glue"
        )
    endif()
    target_link_libraries(matrix_platform
        PUBLIC
            android
            log
    )
endif()
