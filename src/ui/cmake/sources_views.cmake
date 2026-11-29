# Extension slot for Wave 2 Cursor feature views: shelf, diskusage, properties, organizer, tags
# (feat/cursor-feature-views).
target_sources(navigator_ui PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../shelf/shelf_view.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../diskusage/disk_usage_view.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../properties/hash_panel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../properties/properties_view.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../organizer/organizer_view.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../tags/tags_popup.cpp
)
