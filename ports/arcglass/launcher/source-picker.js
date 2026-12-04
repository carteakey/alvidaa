// Keep source browsing in ArcGlass. The foreground controller routes physical
// INPUT here; the vendor software SOURCE command still opens stock inputs.
var sourcesOpen = false, sourceFocus = -1, sourceReturnIndex = 0;
var sourceGeneration = 0, sourcePending = false, sourceRequest = null;
var sourceConfirming = null, sourcePreferredId = null;
var sourcePanel = document.getElementById("source-picker");
var sourceTitle = document.getElementById("source-title");
var sourceGrid = document.getElementById("source-grid");
var sourceStatus = document.getElementById("source-status");
var sourceControls = [], sourceItems = [];

function markSourceFocus(index) {
  var previous = sourceControls[sourceFocus], next = sourceControls[index];
  if (previous && previous !== next) previous.classList.remove("is-focused");
  sourceFocus = index;
  next.classList.add("is-focused");
}
function focusSource(index) {
  if (!sourceControls.length) {
    sourcePanel.focus({preventScroll:true});
    return;
  }
  var target = Math.max(0, Math.min(index, sourceControls.length - 1));
  sourceControls[target].focus({preventScroll:true});
  markSourceFocus(target);
}
function sourceButton(name, detail, action) {
  var button = document.createElement("button"); button.type = "button";
  button.className = "source-choice";
  var title = document.createElement("span"); title.className = "source-name"; title.textContent = name;
  var subtitle = document.createElement("span"); subtitle.className = "source-detail"; subtitle.textContent = detail;
  button.appendChild(title); button.appendChild(subtitle);
  var index = sourceControls.length;
  button.addEventListener("focus", function(){
    if (sourceControls[index] === button) markSourceFocus(index);
  });
  button.addEventListener("click", function(){
    if (sourcesOpen && !sourcePending && !document.hidden && sourceControls[index] === button) action();
  });
  sourceControls.push(button); sourceGrid.appendChild(button);
}
function sourceDescription(source) {
  if (source.id === "AirPlay") return "Share from Apple devices";
  if (source.id === "AnyviewCast") return "Mirror your screen";
  if (source.id === "MusicSharing") return "Play music from your phone";
  if (source.id === "TV") return "Watch TV channels";
  return source.signal ? "Signal detected" : "External input";
}
function clearChoices(title) {
  sourceTitle.textContent = title;
  sourceControls = [];
  sourceFocus = -1;
  sourceGrid.textContent = "";
}
function showSourceChoices(preferredId) {
  sourceConfirming = null;
  clearChoices("Sources");
  var index = 0;
  sourceItems.forEach(function(source, i){
    if (source.id === preferredId) index = i;
    sourceButton(source.name, sourceDescription(source), function(){
      if (sourcePending) return;
      if (source.id === "TV") confirmChannels(source);
      else switchSource(source);
    });
  });
  sourceStatus.textContent = "";
  focusSource(index);
}
function confirmChannels(source) {
  sourceConfirming = source;
  clearChoices("Watch TV channels?");
  sourceButton("Cancel", "Return to Sources", function(){ showSourceChoices(source.id); });
  sourceButton("Watch TV", "Open TV channels", function(){ switchSource(source); });
  sourceStatus.textContent = "";
  focusSource(0);
}
function refreshSources() {
  var generation = ++sourceGeneration;
  if (sourceRequest) sourceRequest.abort();
  sourceRequest = new AbortController();
  var controller = sourceRequest;
  var timeout = setTimeout(function(){ controller.abort(); }, 10000);
  sourcePending = false; sourceConfirming = null; sourceItems = [];
  clearChoices("Sources"); sourceStatus.textContent = "Loading sources…";
  focusSource(0);
  fetch(BOX + "/api/sources", {mode:"cors", signal:controller.signal})
    .then(function(response){ if (!response.ok) throw new Error("Source list unavailable"); return response.json(); })
    .then(function(result){
      if (generation !== sourceGeneration || !sourcesOpen) return;
      if (!result.ok || !Array.isArray(result.sources) || !result.sources.length) throw new Error("No sources returned");
      sourceItems = result.sources.filter(function(source){ return source && source.id != null && typeof source.name === "string"; });
      if (!sourceItems.length) throw new Error("No sources returned");
      showSourceChoices(sourcePreferredId);
    }).catch(function(){
      if (generation !== sourceGeneration || !sourcesOpen) return;
      sourceStatus.textContent = "Could not reach the TV bridge. Retry or press Back.";
      sourceButton("Retry", "Load sources again", refreshSources); focusSource(0);
    }).then(function(){ clearTimeout(timeout); if (sourceRequest === controller) sourceRequest = null; });
}
function openSources(preferredId) {
  if (sourcesOpen) return;
  highlightTile(null);
  sourcePreferredId = typeof preferredId === "string" ? preferredId : null;
  sourceReturnIndex = fi; sourcesOpen = true; sourcePanel.hidden = false;
  refreshSources();
}
function closeSources(restoreFocus) {
  ++sourceGeneration;
  if (sourceRequest) sourceRequest.abort();
  sourceRequest = null; sourcePending = false; sourceConfirming = null; sourcesOpen = false; sourcePanel.hidden = true;
  if (restoreFocus !== false) setFocus(sourceReturnIndex, true);
}
function switchSource(source) {
  if (sourcePending || !sourcesOpen || document.hidden || sourceItems.indexOf(source) < 0 ||
      (source.id === "TV" && sourceConfirming !== source)) return;
  sourcePending = true;
  var generation = sourceGeneration, controller = new AbortController();
  sourceRequest = controller;
  var timeout = setTimeout(function(){ controller.abort(); }, 10000);
  sourceStatus.textContent = "Opening " + source.name + "…";
  fetch(BOX + "/api/source?id=" + encodeURIComponent(source.id), {mode:"cors", signal:controller.signal})
    .then(function(response){ if (!response.ok) throw new Error("Source unavailable"); return response.json(); })
    .then(function(result){
      if (generation !== sourceGeneration || !sourcesOpen) return;
      if (!result.ok) throw new Error("Source unavailable");
      closeSources();
    }).catch(function(){
      if (generation !== sourceGeneration || !sourcesOpen) return;
      sourcePending = false;
      showSourceChoices(source.id);
      sourceStatus.textContent = "Could not open this source. Try again or press Back.";
    }).then(function(){ clearTimeout(timeout); if (sourceRequest === controller) sourceRequest = null; });
}
function sourceKey(e) {
  var key = e.key, index = sourceFocus;
  if (key === "Escape" || key === "Backspace") {
    if (sourceConfirming && !sourcePending) showSourceChoices(sourceConfirming.id);
    else closeSources();
  }
  else if (key === "Enter" || key === " ") {
    swallowOkUntilRelease = true;
    if (sourceControls[index]) sourceControls[index].click();
  } else if (key === "ArrowUp") {
    if (index >= 3) focusSource(index - 3);
  }
  else if (key === "ArrowDown") {
    if (index >= 0 && Math.floor(index / 3) < Math.floor((sourceControls.length - 1) / 3)) {
      focusSource(Math.min(index + 3, sourceControls.length - 1));
    }
  } else if (key === "ArrowLeft" || key === "ArrowRight") {
    var direction = key === "ArrowLeft" ? -1 : 1;
    var next = index + direction;
    if (index >= 0 && next >= 0 && next < sourceControls.length && Math.floor(next / 3) === Math.floor(index / 3)) {
      focusSource(next);
    }
  } else return;
  e.preventDefault();
}
sourcePanel.addEventListener("click", function(e){
  if (e.target === sourcePanel) closeSources();
});
document.addEventListener("visibilitychange", function(){
  if (document.hidden && sourcesOpen) closeSources(false);
});
