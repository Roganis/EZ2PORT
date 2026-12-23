#pragma once

namespace Hypersonik {
    // useAsio: route the mixer output to an ASIO driver instead of WASAPI
    // exclusive mode. asioDriverName: registry name of the driver to use,
    // empty/null = first driver found. Falls back to WASAPI if ASIO fails.
    bool install(bool useAsio = false, const char* asioDriverName = nullptr);
    bool isActive();
    void setMasterVolume(int percent);
}
