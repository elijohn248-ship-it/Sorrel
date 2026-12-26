// UI-only checks: no real update server or installer is contacted in CI.
#include "tests/hooks/hooks.h"
#include "app/shell.h"
#include "core/ui_channel.h"
#include "engine/ui_page.h"
#include "platform/platform.h"
#include "ui/main_window.h"
namespace birch::tests {
BIRCH_TEST_SCENARIO(updateui) {
  Then("send an available update", [] {
    Main()->sidebar_page()->Send("update.state",
      R"({"supported":true,"status":"available","message":"A newer Linux test build is available.","version":"0.0.0+test.42","canInstall":true,"automatic":false,"busy":false})");
  });
  SidebarEvalStep("read the closed update dialog and menu indicator", Main, "update-entry",
    "document.querySelector('#open-update').hidden + '|' + "
    "document.querySelector('#test-update').open + '|' + "
    "document.querySelector('#sidebar-menu').hasAttribute('data-update-available')");
  Then("updates are discoverable without occupying the tab list", [] {
    Expect("updateui", "available update indicated in the sidebar menu",
           "false|false|true", Value("update-entry"));
  });
  SidebarClickStep("open the sidebar menu", Main, "update-menu", "#sidebar-menu summary");
  SidebarClickStep("open the updates dialog", Main, "update-open", "#open-update");
  SidebarEvalStep("read update controls", Main, "update-dialog",
    "[document.querySelector('#test-update').open, "
    "document.querySelector('#update-install').hidden, "
    "document.querySelector('#update-version').textContent].join('|')");
  Then("available update controls are usable", [] {
    Expect("updateui", "available update dialog", "true|false|0.0.0+test.42",
           Value("update-dialog"));
  });
  auto accepted=std::make_shared<int>(0);
  Then("snapshot accepted messages",[accepted] {*accepted=engine::UiStats().accepted;});
  SidebarClickStep("click mocked update install",Main,"update-click","#update-install");
  Then("UI cannot grant installation by displaying a card",[accepted] {
    Expect("updateui","typed install reached browser process","yes",YesNo(engine::UiStats().accepted>*accepted));
    Expect("updateui","no verified app-side update means no installation","no",YesNo(app::Shell::Get().UpdateInstalling()));
    Main()->sidebar_page()->Send("update.state",
      R"({"supported":true,"status":"installing","message":"Waiting for the system installer","canInstall":true,"busy":true})");
  });
  SidebarEvalStep("read disabled install controls",Main,"update-busy",
    "document.getElementById('update-check').disabled+'|'+document.getElementById('update-install').disabled");
  Then("busy controls cannot start a second operation", [] {
    Expect("updateui","busy controls disabled","true|true",Value("update-busy"));
    platform::Log("updateui: hold");
  });
  Sleep(3000);
  SidebarClickStep("close the updates dialog", Main, "update-close", "#close-update");
  SidebarEvalStep("read dismissed update controls", Main, "update-closed",
                  "document.querySelector('#test-update').open");
  Then("dismiss the updates dialog", [] {
    Expect("updateui", "updates dialog closed", "false", Value("update-closed"));
  });
}
}

// BIRCH_TEST=updatehost: the real UpdateHost with the harness's scripted helper
// (BIRCH_UPDATER_DIR). Settings ▸ Updates is read from its own page.
#if defined(__linux__)
#include "app/shell.h"
#include "core/json.h"
#include "ui/settings/settings_card.h"
namespace birch::tests {
namespace {
std::string HostState(const char* key) {
  core::Json state;
  if(!core::ParseJson(app::Shell::Get().UpdateStatus(),&state) || !state.contains(key)) return "missing";
  return state[key].is_string() ? state[key].get<std::string>() : state[key].dump();
}
engine::UiPage* SettingsPage() {return Main()->settings_card()->page();}
void SettingsShows(const std::string& what,const std::string& expected) {
  // Polls: the page draws the state a moment after the app sends it.
  UiEvalStep("read Settings: "+what,SettingsPage,"settings-update",
    "new Promise(done=>{const end=Date.now()+3000;const want="+core::Json(expected).dump()+";const look=()=>{"
    "const id=(n)=>document.getElementById(n);"
    "const now=[id('update-title').textContent,id('update-message').textContent,!id('update-check').hidden,"
    "!id('update-install').hidden].join('|');"
    "if(now===want||Date.now()>end) done(now); else setTimeout(look,50);};look();})");
  Then("Settings shows "+what,[what,expected] {
    Expect("updatehost","Settings: "+what,expected,Value("settings-update"));
  });
}
void Operation(const std::string& name,std::function<void()> act) {
  Do(name,std::move(act),[] {return HostState("busy")=="false";});
}
}
BIRCH_TEST_SCENARIO(updatehost) {
  auto& shell=app::Shell::Get();
  Do("open Settings on Updates",[] {Main()->settings_card()->Show("updates");},
     [] {return SettingsPage() && SettingsPage()->ready();});
  SettingsShows("before a check","Aureo 0.0.0+test.11|Not checked yet.|true|false");
  UiEvalStep("click Check Now",SettingsPage,"click","document.getElementById('update-check').click()");
  SettingsShows("nothing published",
    "Aureo 0.0.0+test.11|No Linux test update has been published yet.|true|false");
  Operation("a check finds a build",[&shell] {shell.CheckForUpdates();});
  const std::string offered="Aureo 0.0.0+test.11|A newer Linux test build is available. "
    "Version 0.0.0+test.12.|false|true";
  SettingsShows("the offered build, beside the running version",offered);
  Then("hold for a picture",[] {platform::Log("updatehost: hold");});
  Sleep(4000);
  Operation("the timer's check fails",[&shell] {shell.CheckForUpdatesAutomatically();});
  SettingsShows("a failed automatic check keeps the offer",offered);
  Then("install, and try to close the window meanwhile",[&shell] {
    shell.InstallUpdate();
    Expect("updatehost","installing","yes",YesNo(shell.UpdateInstalling()));
    Expect("updatehost","the window stays open","no",YesNo(Main()->CanClose(nullptr)));
    Expect("updatehost","and says why","yes",
           YesNo(StartsWith(Main()->last_toast(),"Aureo is installing an update.")));
  });
  Operation("wait for the installation",[] {});
  const std::string reopen="Aureo 0.0.0+test.11|Update installed. Quit and reopen Aureo to use it.|true|false";
  SettingsShows("reopen after installing",reopen);
  Operation("check again without reopening",[&shell] {shell.CheckForUpdates();});
  SettingsShows("a later check still asks to reopen",reopen);
  Then("the app's own state agrees",[] {
    Expect("updatehost","state","installed",HostState("status"));
    Expect("updatehost","installed build","0.0.0+test.12",HostState("version"));
  });
}
}
#endif
