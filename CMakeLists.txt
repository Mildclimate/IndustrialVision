cmake_minimum_required(VERSION 3.21)

project(IndustrialVision
    VERSION 0.1.0
    DESCRIPTION "Industrial vision inspection desktop application"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(IVIS_BUILD_APP "Build the Qt desktop application" ON)

if(IVIS_BUILD_APP)
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Sql Widgets)

    add_library(ivis_core
        src/domain/entities.cpp
        src/application/inspection_service.cpp
    )
    target_include_directories(ivis_core PUBLIC src)

    add_library(ivis_infrastructure
        src/infrastructure/sqlite_repository.cpp
        src/infrastructure/qt_image_source.cpp
        src/infrastructure/otsu_inspection_engine.cpp
        src/infrastructure/simulated_inspection_engine.cpp
        src/infrastructure/file_logger.cpp
    )
    target_include_directories(ivis_infrastructure PUBLIC src)
    target_link_libraries(ivis_infrastructure
        PUBLIC
            ivis_core
            Qt6::Core
            Qt6::Gui
            Qt6::Sql
    )

    add_executable(IndustrialVision MACOSX_BUNDLE
        src/main.cpp
        src/ui/main_window.cpp
    )
    target_include_directories(IndustrialVision PRIVATE src)
    target_link_libraries(IndustrialVision
        PRIVATE
            ivis_infrastructure
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
    )

    if(APPLE)
        set(INDUSTRIALVISION_ICON_FILE
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/IndustrialVision.icns"
        )
        set_source_files_properties("${INDUSTRIALVISION_ICON_FILE}" PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources"
        )
        target_sources(IndustrialVision PRIVATE "${INDUSTRIALVISION_ICON_FILE}")
        set_target_properties(IndustrialVision PROPERTIES
            MACOSX_BUNDLE_ICON_FILE "IndustrialVision.icns"
        )
    endif()

    install(TARGETS IndustrialVision BUNDLE DESTINATION .)

    if(APPLE)
        find_program(MACDEPLOYQT_EXECUTABLE macdeployqt
            HINTS "${Qt6_DIR}/../../../bin"
        )
        if(MACDEPLOYQT_EXECUTABLE)
            set(MACDEPLOYQT_LIBPATH_ARGS)
            find_program(BREW_EXECUTABLE brew)
            if(BREW_EXECUTABLE)
                foreach(QT_FORMULA qtwebengine qtsvg qtvirtualkeyboard qtdeclarative)
                    execute_process(
                        COMMAND "${BREW_EXECUTABLE}" --prefix "${QT_FORMULA}"
                        RESULT_VARIABLE QT_FORMULA_RESULT
                        OUTPUT_VARIABLE QT_FORMULA_PREFIX
                        OUTPUT_STRIP_TRAILING_WHITESPACE
                        ERROR_QUIET
                    )
                    if(QT_FORMULA_RESULT EQUAL 0)
                        list(APPEND MACDEPLOYQT_LIBPATH_ARGS
                            "-libpath=${QT_FORMULA_PREFIX}/lib"
                        )
                    endif()
                endforeach()
            endif()

            add_custom_target(package_macos
                COMMAND "${MACDEPLOYQT_EXECUTABLE}"
                    "$<TARGET_BUNDLE_DIR:IndustrialVision>"
                    -always-overwrite
                    -dmg
                    ${MACDEPLOYQT_LIBPATH_ARGS}
                DEPENDS IndustrialVision
                COMMENT "Deploying Qt frameworks and plugins into the macOS app bundle"
                VERBATIM
            )
        else()
            message(STATUS "macdeployqt not found; the app bundle will require Qt at runtime")
        endif()
    endif()

    include(CTest)
    if(BUILD_TESTING)
        add_executable(IndustrialVisionTests
            tests/test_main.cpp
        )
        target_include_directories(IndustrialVisionTests PRIVATE src)
        target_link_libraries(IndustrialVisionTests
            PRIVATE
                ivis_infrastructure
                Qt6::Core
                Qt6::Gui
                Qt6::Sql
        )
        add_test(NAME IndustrialVisionTests COMMAND IndustrialVisionTests)
    endif()
endif()
