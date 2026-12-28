/* Native alvidaa UI. MIT; design attribution in reference/LICENSE. */
#ifndef ALVIDAA_NATIVE_SHELL_HPP
#define ALVIDAA_NATIVE_SHELL_HPP
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include "../native_settings_contracts.hpp"
namespace alvidaa {
enum Key { Up, Down, Left, Right, Select, Back, Home, Digit0, Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9, KeyCount };
enum Action { Launch, Input, Settings, ReturnToTV, AdjustSetting, RemoveNativeApp, ViewNativeAppLog, SelectLauncher };
struct Hooks {
    bool navigationOnly=false;
    bool plexTrial=false;
    // The plexTrial traversal target; "42" is Plex, other IDs are catalog apps.
    std::string trialApp="42";
    // With navigationOnly: one supervised legacy volume step through the installed adapter.
    bool settingsTrial=false;
    // Journey trial: the normal production UI plus Shell::appTrial.
    bool journeyTrial=false;
    bool guardBootApp=false;
    std::string bootIdentity;
    void *context=nullptr;
    // Data cannot grant authority. The integration checks ownership and policy.
    bool (*action)(void *,Action,const std::string &,bool physical)=nullptr;
    void (*announce)(void *,const std::string &)=nullptr;
    bool (*setting)(void *,unsigned,int &,int &,int &)=nullptr;
    // A volume or mute step settled. True when the integration shows its own
    // slider, which replaces the text toast.
    bool (*volume)(void *,int level,bool muted)=nullptr;
};
class Shell {
public:
    Shell(int assetsDirectory,int stateDirectory,Hooks hooks=Hooks());
    ~Shell();
    Shell(const Shell&)=delete;Shell& operator=(const Shell&)=delete;
    bool catalog(const std::string &json);
    // Installed executable launchers snapshot (launchers.json); optional.
    bool launchers(const std::string &json);
    // Native model input overlay. Null expires freshness, retaining saved labels.
    bool deviceInputs(const char *json);
    // Fixed-contract, bounded callbacks; unresolved requests prevent adapter replacement.
    // Rendering remains native; callbacks may only submit/poll cached model work.
    bool settingsAdapter(native_settings::Adapter);
    bool key(Key,bool down,uint64_t monotonicMs);
    bool hotkey(int kind,const char *appId,const char *name,uint64_t monotonicMs);
    void notifyText(const std::string &text,uint64_t monotonicMs);
    void nativeLogReady(const std::string &appId,const std::string &status,uint64_t monotonicMs);
    // One private trial sequence only: Down pair, then Select pair. No replay.
    bool navigation(unsigned step,Key,bool down,uint64_t monotonicMs);
    // Finite injected test input: open Apps, then bounded Right pairs to app42.
    // The caller cannot supply a key, ID or coordinate.
    Key plexTrialKey(unsigned step) const;
    bool plexTrialRestored() const;
    bool plexTrial(unsigned step,uint64_t monotonicMs);
    // Settings trial only: read volume through the installed adapter, then take
    // exactly one from->to (+/-1) step via the same TV-settings row path as Left/Right.
    bool settingsTrialRead(int &value,int &minimum,int &maximum,bool &qualified) const;
    bool settingsTrialStep(int from,int to,uint64_t monotonicMs);
    bool settingsTrialResult(int &result,int &setterStatus) const;
    // Source trial only: focus the named input tile on the Dock and activate it
    // through the ordinary tile path (physical=true, supervised test input).
    // -1: not on the Dock input list (yet); 1: the tile activation ran.
    int sourceTrial(const std::string &id,uint64_t monotonicMs);
    // Journey trial only: open Apps, focus the named app tile and activate it
    // through the ordinary tile path (physical=true, supervised test input).
    // -1: not in the Apps overlay (yet); 1: the tile activation ran.
    int appTrial(const std::string &id,uint64_t monotonicMs);
    bool pointer(int x,int y,bool activate,unsigned displayedRevision,uint64_t monotonicMs);
    bool tick(uint64_t monotonicMs,int64_t wallMs);
    // False retains ownership, raster and polling. Must succeed before destruction
    // or any caller releases graphics/resources; adapter context stays alive until then.
    bool suspend();
    void resume(uint64_t monotonicMs,int64_t wallMs);
    // STR standby wake: re-arms boot input / auto-switch without firing on ordinary Home.
    void onStrResume(uint64_t monotonicMs);
    // After resume(): the integration refused an app admission before any release or request.
    void appLaunchRefused();
    // Physical-input "No signal" overlay mode (burn-in-safe drifting card over dark background).
    void setNoSignal(bool active,const std::string &inputId,const std::string &label,unsigned step);
    // Renders onto the caller's native window (IDirectFBSurface *) via GLES3 and swaps.
    // suspend() detaches the window, so suspend before releasing it.
    // Under FMTV_HOST_PBUFFER / FMTV_RASTER_TEST, window==nullptr renders to a host pbuffer.
    bool render(void *window=nullptr);
#if defined(FMTV_HOST_PBUFFER) || defined(FMTV_RASTER_TEST)
    const uint32_t *hostPixels() const;
#endif
    unsigned revision() const;
    unsigned missingGlyphs() const;
    uint64_t lastRenderMicros() const;
    std::string status() const;
    // UI state only, in an owned ephemeral directory; never action authority.
    bool saveView(int directory) const;
    bool restoreView(int directory);
private:
    struct Impl;std::unique_ptr<Impl> p;
};
}
#endif
