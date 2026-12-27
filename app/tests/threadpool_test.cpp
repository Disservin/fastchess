#include <core/threading/threadpool.hpp>

#include <doctest/doctest.hpp>

using namespace fastchess;

TEST_SUITE("ThreadPool") {
    TEST_CASE("Resize sets the number of threads") {
        util::ThreadPool pool(1);
        CHECK(pool.getNumThreads() == 1);

        pool.resize(4);
        CHECK(pool.getNumThreads() == 4);

        pool.resize(2);
        CHECK(pool.getNumThreads() == 2);
    }
}
