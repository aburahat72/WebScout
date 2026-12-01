add_executable(webscout_unit_tests
    test_error.cpp
    test_logger.cpp
    test_config.cpp
    test_application.cpp
    test_bm25.cpp
    test_crawl_store.cpp
    test_crawler.cpp
    test_document_store.cpp
    test_http_client.cpp
    test_html_parser.cpp
    test_inverted_index.cpp
    test_query_engine.cpp
    test_robots_txt.cpp
    test_tokenizer.cpp
    test_url.cpp
    test_url_frontier.cpp
)

target_link_libraries(webscout_unit_tests
    PRIVATE
        WebScout::Core
        GTest::gtest_main
)

webscout_set_warnings(webscout_unit_tests)

include(GoogleTest)
gtest_discover_tests(webscout_unit_tests)
