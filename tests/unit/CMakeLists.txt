## wynpix_tests (Qt Test)

set(WYNPIX_APP_SOURCE_DIR "${PROJECT_SOURCE_DIR}/src")

qt_add_executable(wynpix_tests
    main.cpp
    tst_animationplayer.cpp
    tst_colortransform.cpp
    tst_wynpix.cpp
    testanimations.h
    tst_imagefilter.cpp
    tst_imageviewportcontroller.cpp
    tst_tilegrid.cpp
    tst_viewportinteraction.cpp
    tst_viewtransform.cpp
    tst_decodedpixels.cpp
    tst_decodebudget.cpp
    tst_quickshell.cpp
    tst_singleinstance.cpp
    tst_windowstate.cpp
    tst_upscaledecision.cpp
    tst_devicelosspolicy.cpp
    tst_windowtitle.cpp
    tst_uimetrics.cpp
    tst_overlays.cpp
    tst_thumbnailstrip.cpp
    tst_stripmasonry.cpp
    tst_thumbnailcache.cpp
    tst_thumbnailgeometry.cpp
    tst_thumbnailtaskregistry.cpp
    tst_folderview.cpp
    tst_contextmenu.cpp
    tst_crop.cpp
    tst_svgrasterizer.cpp
    tst_dialogs.cpp
    tst_settingseditor.cpp
    tst_batchprint.cpp
    tst_viewertoggles.cpp
    tst_navigationthrottle.cpp
    tst_rendererrorchannel.cpp
    tst_hdrsource.cpp
    tst_settingsvaluemapping.cpp
    tst_navigationhistory.cpp
    tst_tabmanager.cpp
    tst_imagelib.cpp
    tst_apng.cpp
    tst_coldstartwindow.cpp
    tst_comfyjsonsanitizer.cpp
    ../fakes/fakebatchconversionservice.h
    ../fakes/fakesettingsstores.h
    "${WYNPIX_APP_SOURCE_DIR}/components/viewmode/viewmodecontroller.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/navigation/navigationhistory.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/navigation/tabmanager.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/navigation/tabmanager.h"
    "${WYNPIX_APP_SOURCE_DIR}/components/shellinfo/windowtitle.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/singleinstance/singleinstancechannel.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/upscaler/upscaledecision.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/upscaler/devicelosspolicy.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/windowstate/windowstatecontroller.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/sourcecontainers/decodedpixels.cpp"
    # HdrToneMapper::toSdr, the SDR conversion DecodedPixels is given.
    "${WYNPIX_APP_SOURCE_DIR}/utils/hdrtonemapper.cpp"
    # ImageLib scalers and colour adjustments (tst_imagelib.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/utils/imagelib.cpp"
    # The auto white balance of ImageLib and ImageRenderItem.
    "${WYNPIX_APP_SOURCE_DIR}/utils/autocoloradjustments.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/sourcecontainers/thumbnail.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/cache/decodedthumbnailcache.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/cache/thumbnailcache.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/cache/thumbnailcachemaintenance.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/thumbnailer/thumbnailgeometry.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/thumbnailer/thumbnailtaskregistry.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/gui/quick/adapters/directoryviewadapter.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/gui/quick/adapters/themesnapshotbuilder.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/themestore.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/actions.cpp"
    # The shortcut table rules (tst_wynpix.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/components/actionmanager/shortcutmap.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/inputmap.cpp"
    # The keyboard repeat interval (tst_navigationthrottle.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/utils/keyboardrepeat.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/shortcutbuilder.cpp"
    # The application's Settings under SettingsValueMapping (golden-ini test).
    "${WYNPIX_APP_SOURCE_DIR}/gui/settingseditor/settingsvaluemapping.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/settings.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/formatregistry.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/script.cpp"
    # The cold-start reveal (tst_coldstartwindow.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/gui/controllers/coldstartwindowcontroller.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/gui/ports/uievents.h"
    "${WYNPIX_APP_SOURCE_DIR}/utils/startuptiming.cpp"
    # The ComfyUI JSON sanitizer (tst_comfyjsonsanitizer.cpp) and ImageSizeProvider
    # (tst_folderview.cpp -> DocumentInfo -> ArchiveVfs + ComfyKSamplerParser).
    "${WYNPIX_APP_SOURCE_DIR}/components/comfymetadata/comfyjsonsanitizer.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/comfymetadata/comfyksamplerparser.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/comfymetadata/pngtextchunkreader.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/imagesizeprovider.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/sourcecontainers/documentinfo.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/archivevfs.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/stuff.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/3rdparty/kimageformats/sevenzipreader_p.cpp"
)

# Components under test are compiled from the application sources and use
# the application's include root.
set(_wynpix_tests_zlib_dir "${CMAKE_SOURCE_DIR}/formats/zlib-ng/${WYNPIX_DEPS_INSTALL_NAME}")
target_include_directories(wynpix_tests PRIVATE
    "${WYNPIX_APP_SOURCE_DIR}"
    "${_wynpix_tests_zlib_dir}/include"
    # In-memory stores of the settings editor (also used by wynpix_qml_tests).
    "${CMAKE_CURRENT_SOURCE_DIR}/../fakes"
)

target_link_libraries(wynpix_tests PRIVATE
    Qt6::Core
    Qt6::Gui
    # SingleInstanceChannel (QLocalServer / QLocalSocket).
    Qt6::Network
    Qt6::Sql
    Qt6::Test
    Qt6::Quick
    # TileGrid, ImageFilterMode (moc data of RenderEnums), colour transform
    # plans and ColorLutBuilder.
    wynpix_render
    # ImageViewportController and FramePresentationTracker; the view
    # components (ViewTransform, ViewportInteraction, AnimationPlayer, ...)
    # come with it.
    wynpix_ui
    # ArchiveVfs and PngTextChunkReader (DocumentInfo -> ImageSizeProvider).
    wynpix_miniz
    wynpix_7z_sdk
    wynpix_unrar_sdk
    "${_wynpix_tests_zlib_dir}/lib/zlib.lib"
    # DwmSetWindowAttribute (WindowStateController suppresses DWM transitions
    # while switching to and from fullscreen).
    dwmapi
)

if(EXISTS "${_wynpix_tests_zlib_dir}/bin/zlib1.dll")
    add_custom_command(TARGET wynpix_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_wynpix_tests_zlib_dir}/bin/zlib1.dll"
            "$<TARGET_FILE_DIR:wynpix_tests>/"
        COMMENT "Deploying zlib1.dll for wynpix_tests..."
    )
endif()

# The APNG tests load the PNG image plugin itself (tst_apng.cpp); it is not
# built without libspng.
if(TARGET kimg_png)
    add_dependencies(wynpix_tests kimg_png)
    target_compile_definitions(wynpix_tests PRIVATE
        WYNPIX_TEST_PNG_PLUGIN="$<TARGET_FILE:kimg_png>")
endif()

wynpix_configure_test(wynpix_tests)
