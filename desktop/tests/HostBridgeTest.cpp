// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/tests/HostBridgeTest.cpp — the web app <-> desktop host message contract (story 7-11, spec D5):
// parsing (valid / invalid / unknown op), the trusted-page guard, the external-URL filter, the state
// and devices documents. No framework: non-zero exit on any failure.
#include "HostBridgeProtocol.h"

#include <cstdio>

using namespace nxdesk::hostbridge;

namespace
{
unsigned failures = 0;
void check (const char* tag, bool ok)
{
    std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", tag);
    if (! ok) ++failures;
}
Request p (const char* s) { return parse (json::parse (s)); }
}

int main()
{
    // ---- what is ours ----
    check ("iPlug2 message is not ours", ! isOurs (json::parse (R"({"msg":"SKPFUI"})")));
    check ("non-string op is not ours", ! isOurs (json::parse (R"({"op":3})")));
    check ("array is not ours", ! isOurs (json::parse ("[1]")));
    check ("unknown op", p (R"({"op":"format.disk"})").op == Op::Unknown);

    // ---- simple ops ----
    check ("hello", p (R"({"op":"hello"})").op == Op::Hello);
    check ("retry", p (R"({"op":"retry"})").op == Op::Retry);
    check ("quit", p (R"({"op":"quit"})").op == Op::Quit);
    check ("update.check", p (R"({"op":"update.check"})").op == Op::UpdateCheck);
    check ("audio.list, no api", p (R"({"op":"audio.list"})").op == Op::AudioList);
    check ("audio.list, api", p (R"({"op":"audio.list","api":"core"})").api == "core");
    check ("audio.list, bad api", p (R"({"op":"audio.list","api":7})").op == Op::Invalid);

    // ---- audio.set ----
    {
        const auto r = p (R"({"op":"audio.set","api":"core","input":"","output":"MacBook Air Speakers","sampleRate":44100,"bufferFrames":128})");
        check ("audio.set valid", r.op == Op::AudioSet && r.audio.output == "MacBook Air Speakers"
                                  && r.audio.input.empty() && r.audio.sampleRate == 44100 && r.audio.bufferFrames == 128);
    }
    check ("audio.set 96 kHz refused", p (R"({"op":"audio.set","api":"","input":"","output":"","sampleRate":96000,"bufferFrames":256})").op == Op::Invalid);
    check ("audio.set odd buffer refused", p (R"({"op":"audio.set","api":"","input":"","output":"","sampleRate":48000,"bufferFrames":100})").op == Op::Invalid);
    check ("audio.set negative buffer refused", p (R"({"op":"audio.set","api":"","input":"","output":"","sampleRate":48000,"bufferFrames":-256})").op == Op::Invalid);
    check ("audio.set float rate refused", p (R"({"op":"audio.set","api":"","input":"","output":"","sampleRate":48000.5,"bufferFrames":256})").op == Op::Invalid);
    check ("audio.set missing output refused", p (R"({"op":"audio.set","api":"","input":"","sampleRate":48000,"bufferFrames":256})").op == Op::Invalid);
    check ("audio.set long name refused",
           parse ({ { "op", "audio.set" }, { "api", "" }, { "input", "" }, { "output", std::string (300, 'x') },
                    { "sampleRate", 48000 }, { "bufferFrames", 256 } }).op == Op::Invalid);

    // ---- network / settings ----
    check ("network.set open", p (R"({"op":"network.set","open":true})").flag);
    check ("network.set string refused", p (R"({"op":"network.set","open":"yes"})").op == Op::Invalid);
    check ("settings.set confirmQuit false", p (R"({"op":"settings.set","confirmQuit":false})").op == Op::SettingsSet
                                             && ! p (R"({"op":"settings.set","confirmQuit":false})").flag);
    check ("settings.set missing refused", p (R"({"op":"settings.set"})").op == Op::Invalid);

    // ---- openExternal ----
    check ("openExternal https", p (R"({"op":"openExternal","url":"https://github.com/"})").op == Op::OpenExternal);
    check ("openExternal file refused", p (R"({"op":"openExternal","url":"file:///etc/passwd"})").op == Op::Invalid);
    check ("openExternal javascript refused", p (R"js({"op":"openExternal","url":"javascript:alert(1)"})js").op == Op::Invalid);
    check ("openExternal space refused", p (R"({"op":"openExternal","url":"https://a b"})").op == Op::Invalid);
    check ("openExternal bare scheme refused", p (R"({"op":"openExternal","url":"https://"})").op == Op::Invalid);

    // ---- trusted page ----
    check ("loopback web app trusted", isTrustedPage ("http://127.0.0.1:8088/", 8088));
    check ("other port refused", ! isTrustedPage ("http://127.0.0.1:8089/", 8088));
    check ("local page refused", ! isTrustedPage ("", 8088));
    check ("lan address refused", ! isTrustedPage ("http://192.168.1.4:8088/", 8088));
    check ("no bridge refused", ! isTrustedPage ("http://127.0.0.1:0/", 0));

    // ---- documents ----
    {
        State s;
        s.audio.running = true;
        s.audio.choice.output = "Sortie \"intégrée\" </script>";
        s.urls = { "http://127.0.0.1:8088/" };
        s.appVersion = "1.0.0";
        const auto j = stateJson (s);
        check ("state op + version", j["op"] == "state" && j["version"] == kVersion);
        check ("state audio", j["audio"]["running"] == true && j["audio"]["choice"]["output"] == s.audio.choice.output);
        check ("state network", j["network"]["urls"].size() == 1 && j["network"]["exposed"] == false);
        check ("state confirmQuit", j["settings"]["confirmQuit"] == true);
        const auto js = dispatchScript (j);
        bool ascii = true;
        for (unsigned char c : js) if (c >= 0x80) ascii = false;
        check ("dispatch script is ASCII", ascii);
        check ("dispatch script names the event", js.find ("'openpreamp-host'") != std::string::npos);
        check ("dispatch script round-trips", json::parse (js.substr (js.find ("{detail:") + 8, js.size() - js.find ("{detail:") - 8 - 3)) == j);
    }
    {
        const auto j = devicesJson ("core", { { "core", "CoreAudio" } }, { { 1, "Scarlett", 2, 4, false, true, { 48000 } } });
        check ("devices", j["op"] == "devices" && j["apis"][0]["name"] == "CoreAudio" && j["devices"][0]["outputs"] == 4
                          && j["devices"][0]["defaultOutput"] == true && j["sampleRates"].size() == 2);
    }

    std::printf ("%s (%u failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
