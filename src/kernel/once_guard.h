// Running OCCT code so that nothing it raises escapes, and once-only set-ups that survive a failure (task T-004;
// callOnceGuarded: T-080 round 9). No OpenCASCADE header, so the tests can use it.
#pragma once

#include <mutex>
#include <stdexcept>
#include <string>

namespace ray::kernel::detail {

// Runs thunk(context). Standard_Failure, std::exception, any other C++ exception and, on Windows, a
// structured exception (access violation, stack overflow, a delay-loaded DLL that is missing) are caught
// and described in `message`. Returns true when thunk returned normally. Never throws.
using GuardedThunk = void (*)(void*);
bool runGuarded(GuardedThunk thunk, void* context, std::string& message) noexcept;

// std::call_once(flag, body) for a body that runs OCCT code. A structured exception (a delay-loaded OCCT DLL that
// cannot be loaded, an access violation) that leaves std::call_once for an outer runGuarded() never completes the once:
// MSVC's call_once is InitOnceBeginInitialize/InitOnceComplete, and the exception unwinds past the completion, so the
// flag stays claimed and every later caller waits for it forever (an import after a failed one hung, T-080 round 9).
// Here anything the body raises leaves the once as a C++ exception (std::runtime_error with the description), which
// call_once handles: the flag stays unset and the next caller runs the body again. Call it inside guarded().
template <class F>
void callOnceGuarded(std::once_flag& flag, F&& body)
{
    std::call_once(flag, [&] {
        auto run = [&]() {
            body();
        };
        std::string message;
        if (!runGuarded([](void* context) { (*static_cast<decltype(run)*>(context))(); }, &run, message))
            throw std::runtime_error(message);
    });
}

} // namespace ray::kernel::detail
