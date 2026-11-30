#include "doctest.h"

#include <ostream>
#include <stdexcept>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#include <objbase.h>
#endif

#include "miniaudio.h"
#include "platform/audio_thread.h"

using eosr::platform::audio_thread;

TEST_CASE("audio operations retain their owner across callers and nested commands") {
    audio_thread owner;
    const std::thread::id caller = std::this_thread::get_id();
    std::thread::id initialized_on;
    std::thread::id enumerated_on;
    std::thread::id stopped_on;
    std::thread::id nested_on;
    owner.run([&]() { initialized_on = std::this_thread::get_id(); });
    std::thread query([&]() {
        owner.run([&]() { enumerated_on = std::this_thread::get_id(); });
    });
    query.join();
    owner.run([&]() {
        owner.run([&]() { nested_on = std::this_thread::get_id(); });
        stopped_on = std::this_thread::get_id();
    });
    CHECK(initialized_on != caller);
    CHECK(enumerated_on == initialized_on);
    CHECK(stopped_on == initialized_on);
    CHECK(nested_on == initialized_on);
}

TEST_CASE("an audio operation failure does not terminate its owner thread") {
    audio_thread owner;
    CHECK_THROWS_AS(owner.run([]() { throw std::runtime_error("device failure"); }),
                    std::runtime_error);
    bool recovered = false;
    owner.run([&]() { recovered = true; });
    CHECK(recovered);
}

TEST_CASE("audio context preserves the worker COM apartment and leaves the caller STA intact") {
#if defined(_WIN32)
    struct sta_scope {
        HRESULT result;
        sta_scope() : result(CoInitializeEx(0, COINIT_APARTMENTTHREADED)) {}
        ~sta_scope() { if (SUCCEEDED(result)) CoUninitialize(); }
    } caller;
    REQUIRE(SUCCEEDED(caller.result));
#endif
    audio_thread owner;
    ma_context context;
    const ma_backend backend = ma_backend_null;
    ma_result result = MA_ERROR;
    // The null backend exercises the real context/COM lifetime without opening a microphone.
    owner.run([&]() { result = ma_context_init(&backend, 1, 0, &context); });
    REQUIRE(result == MA_SUCCESS);
#if defined(_WIN32)
    HRESULT retained = S_OK;
    std::thread query([&]() {
        owner.run([&]() {
            retained = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
            if (SUCCEEDED(retained)) CoUninitialize();
        });
    });
    query.join();
    CHECK(retained == RPC_E_CHANGED_MODE);
#endif
    owner.run([&]() { ma_context_uninit(&context); });
#if defined(_WIN32)
    HRESULT released = E_FAIL;
    owner.run([&]() {
        released = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(released)) CoUninitialize();
    });
    CHECK(released == S_OK);
    const HRESULT caller_still_sta = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    CHECK(caller_still_sta == S_FALSE);
    if (SUCCEEDED(caller_still_sta)) CoUninitialize();
#endif
}
