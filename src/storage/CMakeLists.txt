ludoris_add_library(ludoris_storage LINK ludoris_domain ludoris_platform unofficial::sqlite3::sqlite3 ZLIB::ZLIB)
target_link_libraries(ludoris_storage PUBLIC shell32 ole32)
