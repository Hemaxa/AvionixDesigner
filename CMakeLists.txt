cmake_minimum_required(VERSION 3.19)
project(AvionixDesigner VERSION 1.0.20 LANGUAGES CXX)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Widgets Xml Svg SerialPort)

qt_standard_project_setup()

set(APP_ICON_DIR "${CMAKE_SOURCE_DIR}/res/app-icons")
set(APP_ICON_ICO "${APP_ICON_DIR}/AvionixDesigner.ico")
set(APP_ICON_ICNS "${APP_ICON_DIR}/AvionixDesigner.icns")
set(APP_ICON_RC "${APP_ICON_DIR}/AvionixDesigner.rc")

set(APP_PLATFORM_ICON_RESOURCE)
if(WIN32)
    set(APP_PLATFORM_ICON_RESOURCE "${APP_ICON_RC}")
elseif(APPLE)
    set(APP_PLATFORM_ICON_RESOURCE "${APP_ICON_ICNS}")
    set_source_files_properties("${APP_ICON_ICNS}" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
endif()

qt_add_executable(AvionixDesigner
    WIN32 MACOSX_BUNDLE
    ${APP_PLATFORM_ICON_RESOURCE}

    # Точка входа
    src/main.cpp

    # Базовые классы
    src/BaseObject.h
    src/BasePanel.h

    # Внутренняя модель редактора
    src/editor/EditorProjectDocument.h
    src/editor/EditorProjectDocument.cpp
    src/editor/EditorViewState.h
    src/editor/SymmetryCopyObject.h
    src/editor/SymmetryCopyObject.cpp
    src/editor/ObjectReflection.h
    src/editor/ObjectReflection.cpp
    src/editor/ObjectCloner.h
    src/editor/ObjectCloner.cpp
    src/editor/CanvasGeometry.h
    src/editor/CanvasGeometry.cpp
    src/editor/StaticImageDocument.h
    src/editor/StaticImageDocument.cpp
    src/editor/ProjectXmlFile.h
    src/editor/ProjectXmlFile.cpp
    src/editor/EqualSpacing.h
    src/editor/EqualSpacing.cpp
    src/editor/ObjectSnapper.h
    src/editor/ObjectSnapper.cpp
    src/editor/EditorProjectXml.h
    src/editor/EditorProjectXml.cpp

    # Реестр FPGA-схем
    src/schema/FpgaSchemaRegistry.h
    src/schema/FpgaSchemaRegistry.cpp

    # Менеджеры
    src/managers/ProjectManager.h
    src/managers/ProjectManager.cpp
    src/managers/ObjectsManager.h
    src/managers/ObjectsManager.cpp
    src/managers/AppearanceManager.h
    src/managers/AppearanceManager.cpp

    # Панели
    src/panels/LayersPanel.h
    src/panels/LayersPanel.cpp
    src/panels/ViewportPanel.h
    src/panels/ViewportPanel.cpp
    src/panels/SpacingGuidePainter.h
    src/panels/SpacingGuidePainter.cpp
    src/panels/ObjectListPanel.h
    src/panels/ObjectListPanel.cpp
    src/panels/ObjectPropertiesPanel.h
    src/panels/ObjectPropertiesPanel.cpp
    src/panels/StaticImageCanvas.h
    src/panels/StaticImageCanvas.cpp
    src/panels/StaticImageEditorPanel.h
    src/panels/StaticImageEditorPanel.cpp
    src/panels/ObjectLibraryPanel.h
    src/panels/ObjectLibraryPanel.cpp
    src/panels/ViewportSettingsPanel.h
    src/panels/ViewportSettingsPanel.cpp
    src/panels/SelectionToolStrip.h
    src/panels/SelectionToolStrip.cpp
    src/panels/EditorWorkspacePanel.h
    src/panels/EditorWorkspacePanel.cpp
    src/panels/FpgaScreenWidget.h
    src/panels/FpgaScreenWidget.cpp
    src/panels/FpgaStreamingPanel.h
    src/panels/FpgaStreamingPanel.cpp
    src/panels/FpgaSimulatorPanel.h
    src/panels/FpgaSimulatorPanel.cpp
    src/panels/AircraftPositionPanel.h
    src/panels/AircraftPositionPanel.cpp

    # Объекты
    src/objects/RectangleObject.h
    src/objects/RectangleObject.cpp
    src/objects/DashedLineObject.h
    src/objects/DashedLineObject.cpp
    src/objects/RibbonScaleObject.h
    src/objects/RibbonScaleObject.cpp
    src/objects/PitchScaleObject.h
    src/objects/PitchScaleObject.cpp
    src/objects/BankScaleObject.h
    src/objects/BankScaleObject.cpp
    src/objects/CompassScaleObject.h
    src/objects/CompassScaleObject.cpp
    src/objects/EngineScaleObject.h
    src/objects/EngineScaleObject.cpp
    src/fpga/model/EngineScaleFormat.h
    src/objects/ScaleGlyphs.h
    src/objects/RotationObject.h
    src/objects/RotationObject.cpp
    src/objects/StaticGroupObject.h
    src/objects/StaticGroupObject.cpp
    src/objects/OptimizedStaticImageObject.h
    src/objects/OptimizedStaticImageObject.cpp
    src/objects/ImageObject.h
    src/objects/ImageObject.cpp
    src/objects/AviaHorizonObject.h
    src/objects/AviaHorizonObject.cpp
    src/objects/ThreeDViewObject.h
    src/objects/ThreeDViewObject.cpp
    src/objects/TextObject.h
    src/objects/TextObject.cpp

    # Метрики, растры и расположение текста на стороне процессора
    src/text/FontAtlas.h
    src/text/FontAtlasXml.h
    src/text/FontAtlasXml.cpp
    src/text/FontRasterizer.h
    src/text/FontRasterizer.cpp
    src/text/TextLayout.h
    src/text/TextLayout.cpp

    # FPGA Подсистема
    src/fpga/config/FpgaPipelineConfig.h
    src/fpga/config/FpgaPipelineConfig.cpp
    src/fpga/model/FpgaCompiledDocument.h
    src/fpga/model/FpgaCompiledDocument.cpp
    src/fpga/model/FpgaHardwareScene.h
    src/fpga/compiler/FpgaSceneCompiler.h
    src/fpga/compiler/FpgaSceneCompiler.cpp
    src/fpga/compiler/FpgaScalePlaceholder.h
    src/fpga/compiler/FpgaScalePlaceholder.cpp
    src/fpga/compiler/FpgaXmlExporter.h
    src/fpga/compiler/FpgaXmlExporter.cpp
    src/fpga/compiler/ImageResourceBuilder.h
    src/fpga/compiler/ImageResourceBuilder.cpp
    src/fpga/compiler/FpgaResourceLimits.h
    src/fpga/compiler/FpgaResourceLimits.cpp
    src/fpga/model/Layer3dFormat.h
    src/fpga/model/PitchScaleFormat.h
    src/fpga/model/BankScaleFormat.h
    src/fpga/model/CompassScaleFormat.h
    src/fpga/model/ScaleFormat.h
    src/fpga/model/SpeedScaleFormat.h
    src/fpga/packets/FpgaPacket.h
    src/fpga/packets/FpgaPacket.cpp
    src/fpga/packets/FpgaPacketCompiler.h
    src/fpga/packets/FpgaPacketCompiler.cpp
    src/fpga/packets/FpgaPacketFramer.h
    src/fpga/packets/FpgaPacketFramer.cpp
    src/fpga/transport/FpgaPacketDump.h
    src/fpga/transport/FpgaPacketDump.cpp
    src/fpga/transport/FpgaUartTransport.h
    src/fpga/transport/FpgaUartTransport.cpp
    src/fpga/simulator/FpgaSimulator.h
    src/fpga/simulator/FpgaSimulator.cpp
    src/fpga/FpgaProjectPacketBuilder.h
    src/fpga/FpgaProjectPacketBuilder.cpp

    # Окна
    src/windows/MainWindow.h
    src/windows/MainWindow.cpp
    src/windows/NewProjectDialog.h
    src/windows/NewProjectDialog.cpp
    src/windows/SettingsWindow.h
    src/windows/SettingsWindow.cpp
    src/windows/StaticPackingDialog.h
    src/windows/StaticPackingDialog.cpp
    src/windows/FontExportDialog.h
    src/windows/FontExportDialog.cpp

    # Утилиты (header-only)
    src/utils/BitParser.h
    src/utils/ProportionalResize.h
    src/utils/RectanglePainting.h
    src/utils/RasterGeometry.h
    src/utils/AircraftPositionMapping.h
    src/utils/FlowLayout.h
    src/utils/ElidedLabel.h
    src/utils/ApplicationSettings.h
    src/utils/NumericExpression.h
    src/utils/ExpressionSpinBox.h
    src/utils/ApplicationLanguage.h
    src/utils/EditorGestures.h

    # Ресурсы
    res/resources.qrc
)

# Встраиваем перевод Qt: установщик не зависит от языка Windows и внешних .qm.
find_file(AVIONIX_QT_RUSSIAN_TRANSLATION qtbase_ru.qm
    HINTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}"
          "${QT6_INSTALL_PREFIX}/translations"
          "${QT_INTERNAL_ABSOLUTE_TRANSLATIONS_DIR}"
    REQUIRED
)
configure_file("${AVIONIX_QT_RUSSIAN_TRANSLATION}"
    "${CMAKE_CURRENT_BINARY_DIR}/translations/qtbase_ru.qm" COPYONLY)
configure_file(res/translations.qrc.in
    "${CMAKE_CURRENT_BINARY_DIR}/translations.qrc" @ONLY)
target_sources(AvionixDesigner PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/translations.qrc")

target_link_libraries(AvionixDesigner
    PRIVATE
        Qt::Core
        Qt::Widgets
        Qt::Xml
        Qt::Svg
        Qt::SerialPort
)

target_compile_features(AvionixDesigner PRIVATE cxx_std_17)

target_compile_definitions(AvionixDesigner PRIVATE
    APP_VERSION="${PROJECT_VERSION}"
)

# Добавляем директории для include, чтобы не использовать относительные пути
target_include_directories(AvionixDesigner PRIVATE
    ${APP_ICON_DIR}
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/managers
    ${CMAKE_SOURCE_DIR}/src/panels
    ${CMAKE_SOURCE_DIR}/src/objects
    ${CMAKE_SOURCE_DIR}/src/editor
    ${CMAKE_SOURCE_DIR}/src/schema
    ${CMAKE_SOURCE_DIR}/src/windows
    ${CMAKE_SOURCE_DIR}/src/utils
)

set_target_properties(AvionixDesigner PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    AUTORCC ON
    MACOSX_BUNDLE_BUNDLE_NAME "Avionix Designer"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.avionix.designer"
    MACOSX_BUNDLE_ICON_FILE "AvionixDesigner.icns"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
)

option(AVIONIX_BUILD_TESTS "Build protocol and UART integration checks" OFF)
if(AVIONIX_BUILD_TESTS)
    enable_testing()
    add_subdirectory(checks/protocol)
endif()

include(GNUInstallDirs)

install(TARGETS AvionixDesigner
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE" DESTINATION .)

qt_generate_deploy_app_script(
    TARGET AvionixDesigner
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${deploy_script})

set(CPACK_PACKAGE_NAME "AvionixDesigner")
set(CPACK_PACKAGE_VENDOR "Avionix")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "AvionixDesigner")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Avionix Designer interface editor")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_EXECUTABLES "AvionixDesigner" "Avionix Designer")
if(WIN32)
    set(CPACK_GENERATOR "NSIS")
    set(CPACK_PACKAGE_FILE_NAME "AvionixDesigner-${PROJECT_VERSION}-windows-x64")
    set(CPACK_NSIS_DISPLAY_NAME "Avionix Designer")
    set(CPACK_NSIS_PACKAGE_NAME "Avionix Designer")
    set(CPACK_NSIS_MODIFY_PATH ON)
    set(CPACK_NSIS_MUI_ICON "${APP_ICON_ICO}")
    set(CPACK_NSIS_MUI_UNIICON "${APP_ICON_ICO}")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\AvionixDesigner.exe")
    set(CPACK_CREATE_DESKTOP_LINKS "AvionixDesigner")
elseif(APPLE)
    set(CPACK_GENERATOR "DragNDrop")
    set(CPACK_PACKAGE_FILE_NAME "AvionixDesigner-${PROJECT_VERSION}-macos")
    set(CPACK_DMG_VOLUME_NAME "Avionix Designer")
    set(CPACK_DMG_FORMAT "UDZO")
    set(CPACK_DMG_SLA_USE_RESOURCE_FILE_LICENSE ON)
else()
    set(CPACK_GENERATOR "TGZ")
    set(CPACK_PACKAGE_FILE_NAME "AvionixDesigner-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}")
endif()
include(CPack)
