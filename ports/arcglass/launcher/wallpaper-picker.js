// Local wallpaper selection. Only thumbnails load while browsing; a single
// selected 4K image is decoded before replacing the current background.
var WALLPAPERS = [
  { id:"bg1", name:"Wallpaper 1", category:"ALVIDAA", file:"bg1.png" },
  { id:"bg2", name:"Wallpaper 2", category:"ALVIDAA", file:"bg2.png" },
  { id:"bg3", name:"Wallpaper 3", category:"ALVIDAA", file:"bg3.png" }
];
var frostManifest = document.querySelector('meta[name="arcglass-frost"]');
var preparedFrostFiles = frostManifest ? frostManifest.content.split(" ") : [];
var wallpaperOpen = false, wallpaperIndex = 0, wallpaperFocus = 2;
var wallpaperReturnIndex = 0, wallpaperGeneration = 0, wallpaperReady = false;
var wallpaperPending = false, wallpaperRotation = false, wallpaperTimer = null;
var wallpaperPanel = document.getElementById("wallpaper-picker");
var wallpaperGrid = document.getElementById("wallpaper-grid");
var wallpaperStatus = document.getElementById("wallpaper-status");
var rotationButton = document.getElementById("wallpaper-rotation");
var closeWallpaperButton = document.getElementById("wallpaper-close");
var wallpaperControls = [rotationButton, closeWallpaperButton];
var WALLPAPER_INTERVAL = 5 * 60 * 1000;
var WALLPAPER_PAGE_SIZE = 9, wallpaperPage = 0;
var wallpaperPageLabel = document.getElementById("wallpaper-page");

function showWallpaperPage(page) {
  wallpaperPage = Math.max(0, Math.min(page, Math.ceil(WALLPAPERS.length / WALLPAPER_PAGE_SIZE) - 1));
  for (var i = 0; i < WALLPAPERS.length; i++) {
    var cell = wallpaperControls[i + 2];
    cell.hidden = Math.floor(i / WALLPAPER_PAGE_SIZE) !== wallpaperPage;
    // The TV loads hidden img.src values despite loading="lazy". Assign
    // only the visible gallery page, after the picker has actually opened.
    if (wallpaperOpen && !cell.hidden) {
      var image = cell.querySelector("img");
      if (!image.hasAttribute("src")) image.src = image.dataset.src;
    }
  }
  wallpaperPageLabel.textContent = "Page " + (wallpaperPage + 1) + " / " + Math.ceil(WALLPAPERS.length / WALLPAPER_PAGE_SIZE);
}

function updateWallpaperSelection() {
  for (var i = 0; i < WALLPAPERS.length; i++) {
    var cell = wallpaperControls[i + 2], selected = i === wallpaperIndex;
    cell.classList.toggle("selected", selected);
    cell.setAttribute("aria-pressed", selected ? "true" : "false");
  }
}
function loadWallpaper(index, persist) {
  var generation = ++wallpaperGeneration;
  if (wallpaperReady && index === wallpaperIndex) return Promise.resolve(true);
  var wall = WALLPAPERS[index];
  if (!wall) return Promise.reject(new Error("Wallpaper not found"));
  return new Promise(function(resolve, reject) {
    var image = new Image();
    image.onload = function() {
      if (generation !== wallpaperGeneration) return resolve(false);
      document.getElementById("wpsharp").style.backgroundImage = 'url("wallpapers/' + wall.file + '")';
      if (typeof window.arcglassWallpaperMeasured === "function") {
        window.arcglassWallpaperMeasured(wall.file, image.naturalWidth, image.naturalHeight);
      }
      function prepareFrost() {
        if (wallpaperGeneration !== generation) return;
        try {
          var c = document.createElement("canvas"); c.width = 320; c.height = 180;
          var ctx = c.getContext("2d"); ctx.filter = "blur(8px) saturate(1.1)";
          ctx.drawImage(image, -32, -18, 384, 216);
          document.getElementById("frost").style.backgroundImage =
            "linear-gradient(rgba(4,6,12,.18),rgba(4,6,12,.18)),url(" + c.toDataURL("image/jpeg", .85) + ")";
        } catch(e) { document.getElementById("frost").style.backgroundImage = ""; }
      }
      if (window.arcglassDeviceHome && preparedFrostFiles.indexOf(wall.file) !== -1) {
        document.getElementById("frost").style.backgroundImage =
          'linear-gradient(rgba(4,6,12,.18),rgba(4,6,12,.18)),url("/frost/' + wall.file + '")';
      } else if (window.arcglassDeviceHome) {
        document.getElementById("frost").style.backgroundImage = "";
        if (window.requestIdleCallback) requestIdleCallback(prepareFrost, {timeout:650});
        else setTimeout(prepareFrost, 80);
      } else prepareFrost();
      wallpaperIndex = index; wallpaperReady = true;
      updateWallpaperSelection();
      if (persist) {
        try { localStorage.setItem("arcglass.wallpaper", wall.id); } catch(e) {}
      }
      resolve(true);
    };
    image.onerror = function() {
      if (generation !== wallpaperGeneration) return resolve(false);
      reject(new Error("Could not load " + wall.name));
    };
    image.src = "wallpapers/" + wall.file;
  });
}
function scheduleWallpaperRotation() {
  clearTimeout(wallpaperTimer); wallpaperTimer = null;
  if (wallpaperRotation) wallpaperTimer = setTimeout(rotateWallpaper, WALLPAPER_INTERVAL);
}
function rotateWallpaper() {
  if (!wallpaperRotation) return Promise.resolve(false);
  if (wallpaperOpen || sourcesOpen || reorder || okPress || document.hidden || !document.hasFocus() || viewOffset !== 0) {
    scheduleWallpaperRotation(); return Promise.resolve(false);
  }
  return loadWallpaper((wallpaperIndex + 1) % WALLPAPERS.length, true)
    .catch(function(){ return false; }).then(function(changed){ scheduleWallpaperRotation(); return changed; });
}
function toggleWallpaperRotation() {
  wallpaperRotation = !wallpaperRotation;
  rotationButton.textContent = wallpaperRotation ? "Rotate: Every 5 min" : "Rotate: Off";
  rotationButton.setAttribute("aria-pressed", wallpaperRotation ? "true" : "false");
  try { localStorage.setItem("arcglass.wallpaperRotation", String(wallpaperRotation)); } catch(e) {}
  scheduleWallpaperRotation();
}
function focusWallpaper(index) {
  wallpaperFocus = Math.max(0, Math.min(index, wallpaperControls.length - 1));
  if (wallpaperFocus >= 2) showWallpaperPage(Math.floor((wallpaperFocus - 2) / WALLPAPER_PAGE_SIZE));
  wallpaperControls[wallpaperFocus].focus({preventScroll:true});
}
function openWallpapers() {
  highlightTile(null);
  wallpaperReturnIndex = fi; wallpaperOpen = true;
  wallpaperStatus.textContent = "Up/Down browse pages · OK apply · Back close";
  wallpaperPanel.hidden = false;
  focusWallpaper(wallpaperIndex + 2);
}
function closeWallpapers(applied, restoreFocus) {
  if (!applied && wallpaperPending) ++wallpaperGeneration;
  wallpaperPending = false; wallpaperOpen = false; wallpaperPanel.hidden = true;
  if (restoreFocus !== false) setFocus(applied ? topButtons.indexOf(wallpaperButton) : wallpaperReturnIndex, true);
}
function chooseWallpaper(index) {
  wallpaperPending = true;
  wallpaperStatus.textContent = "Loading " + WALLPAPERS[index].name + "…";
  loadWallpaper(index, true).then(function(changed) {
    if (changed && wallpaperOpen) { wallpaperPending = false; closeWallpapers(true); }
    scheduleWallpaperRotation();
  }).catch(function(error) {
    wallpaperPending = false; wallpaperStatus.textContent = error.message + " · choose another wallpaper or press Back";
  });
}
function wallpaperKey(e) {
  var key = e.key, index = wallpaperFocus;
  if (key === "Escape" || key === "Backspace") { closeWallpapers(false); e.preventDefault(); return; }
  if (key === "Enter" || key === " ") {
    e.preventDefault(); swallowOkUntilRelease = true;
    if (index === 0) toggleWallpaperRotation();
    else if (index === 1) closeWallpapers(false);
    else chooseWallpaper(index - 2);
    return;
  }
  if (key === "ArrowLeft" || key === "ArrowRight") {
    var direction = key === "ArrowLeft" ? -1 : 1;
    if (index < 2) focusWallpaper(Math.max(0, Math.min(index + direction, 1)));
    else if ((index - 2) % 3 + direction >= 0 && (index - 2) % 3 + direction < 3) focusWallpaper(index + direction);
  } else if (key === "ArrowUp") {
    if (index >= 2 + wallpaperPage * WALLPAPER_PAGE_SIZE + 3) focusWallpaper(index - 3);
    else if (index >= 2 && wallpaperPage > 0) focusWallpaper(index - 3);
    else if (index >= 2) focusWallpaper(index === 2 ? 0 : 1);
  } else if (key === "ArrowDown") {
    if (index < 2) focusWallpaper(2 + wallpaperPage * WALLPAPER_PAGE_SIZE + index);
    else if (Math.floor((index - 2) / 3) < Math.floor((WALLPAPERS.length - 1) / 3)) {
      focusWallpaper(Math.min(index + 3, wallpaperControls.length - 1));
    }
  } else return;
  e.preventDefault();
}
function initWallpapers() {
  var saved = "";
  try {
    saved = localStorage.getItem("arcglass.wallpaper") || "";
    wallpaperRotation = localStorage.getItem("arcglass.wallpaperRotation") === "true";
  } catch(e) {}
  WALLPAPERS.forEach(function(wall, index) {
    if (wall.id === saved) wallpaperIndex = index;
    var button = document.createElement("button"); button.type = "button"; button.className = "wall-card";
    button.setAttribute("aria-label", wall.name + ", " + wall.category);
    var im = document.createElement("img"); im.alt = ""; im.loading = "lazy";
    im.dataset.src = "wallpapers/thumbs/" + wall.id + ".jpg";
    var caption = document.createElement("div"); caption.className = "wall-caption";
    var name = document.createElement("span"); name.className = "wall-name"; name.textContent = wall.name;
    var category = document.createElement("span"); category.className = "wall-category"; category.textContent = wall.category;
    caption.appendChild(name); caption.appendChild(category); button.appendChild(im); button.appendChild(caption);
    button.addEventListener("focus", function(){ wallpaperFocus = index + 2; });
    button.addEventListener("click", function(){ chooseWallpaper(index); });
    wallpaperGrid.appendChild(button); wallpaperControls.push(button);
  });
  rotationButton.textContent = wallpaperRotation ? "Rotate: Every 5 min" : "Rotate: Off";
  rotationButton.setAttribute("aria-pressed", wallpaperRotation ? "true" : "false");
  rotationButton.addEventListener("focus", function(){ wallpaperFocus = 0; });
  closeWallpaperButton.addEventListener("focus", function(){ wallpaperFocus = 1; });
  rotationButton.addEventListener("click", toggleWallpaperRotation);
  closeWallpaperButton.addEventListener("click", function(){ closeWallpapers(false); });
  updateWallpaperSelection();
  showWallpaperPage(Math.floor(wallpaperIndex / WALLPAPER_PAGE_SIZE));
  function initialWallpaper() {
    if (wallpaperGeneration) return;
    loadWallpaper(wallpaperIndex, false).catch(function() {
      return loadWallpaper(0, false).catch(function(){ flash("wallpaper unavailable"); });
    });
  }
  if (window.arcglassDeviceHome) {
    var preview = WALLPAPERS[wallpaperIndex].id + ".jpg";
    document.getElementById("wpsharp").style.backgroundImage = 'url("wallpapers/thumbs/' + preview + '")';
    requestAnimationFrame(function() { requestAnimationFrame(function() { setTimeout(initialWallpaper, 0); }); });
  } else initialWallpaper();
  scheduleWallpaperRotation();
}
