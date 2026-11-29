# Extension slot for Wave 1 Cursor visual theme, command bar, and speed test
# (feat/cursor-visual-theme).
find_package(PNG REQUIRED)
target_sources(navigator_ui PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../toolbar/command_bar_view.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../settings/speed_test_view.cpp
)
# appearance_page.cpp / theme.cpp / icons.cpp / background.cpp / painter.cpp are already in
# navigator_ui; this slot adds new modules and links libpng for icon-pack PNG decoding.
target_link_libraries(navigator_ui PRIVATE PNG::PNG)
