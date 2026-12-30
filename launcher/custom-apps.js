/* Custom web app tiles: validation and launcher ordering.
 *
 * Shared by settings.html (browser) and launcher/alvidaa-home.test.cjs
 * (node --test) so the client-side rules are exercised offline. The server
 * re-validates everything in server/vidaa_server.py; these rules exist to give
 * immediate feedback before a round trip.
 */
(function (root, factory) {
  var api = factory();
  if (typeof module === "object" && module.exports) module.exports = api;
  else root.AlvidaaCustomApps = api;
}(typeof self !== "undefined" ? self : this, function () {
  "use strict";

  var NAME_MAX = 60;
  var URL_MAX = 2048;
  var GLYPH_MAX = 8;

  function cleanField(value, field, limit) {
    if (typeof value !== "string") return { error: field + " is required" };
    var text = value.trim();
    if (!text) return { error: field + " is required" };
    if (text.length > limit) {
      return { error: field + " must be at most " + limit + " characters" };
    }
    if (/[\u0000-\u001f\u007f]/.test(text)) {
      return { error: field + " must not contain control characters" };
    }
    return { value: text };
  }

  function validateUrl(value) {
    var checked = cleanField(value, "url", URL_MAX);
    if (checked.error) return checked;
    var text = checked.value;
    if (/\s/.test(text)) return { error: "url must not contain spaces" };
    // new URL() accepts "http:example.com" without the "//" and infers no host,
    // which the server rejects; require the scheme separator up front.
    if (!/^https?:\/\//i.test(text)) {
      return { error: "url must start with http:// or https://" };
    }
    var parsed;
    try {
      parsed = new URL(text);
    } catch (e) {
      return { error: "url must start with http:// or https://" };
    }
    if (parsed.protocol !== "http:" && parsed.protocol !== "https:") {
      return { error: "url must start with http:// or https://" };
    }
    if (!parsed.hostname) {
      return { error: "url must include a host, for example https://example.com/" };
    }
    return { value: text };
  }

  function validateDraft(draft) {
    draft = draft || {};
    var name = cleanField(draft.name, "name", NAME_MAX);
    if (name.error) return name;
    var url = validateUrl(draft.url);
    if (url.error) return url;
    var glyph = { value: "" };
    if (typeof draft.glyph === "string" && draft.glyph.trim()) {
      glyph = cleanField(draft.glyph, "glyph", GLYPH_MAX);
      if (glyph.error) return glyph;
    }
    return { value: { name: name.value, url: url.value, glyph: glyph.value } };
  }

  function partition(shortcuts) {
    var custom = [];
    var configured = [];
    (shortcuts || []).forEach(function (shortcut) {
      if (!shortcut || typeof shortcut.name !== "string" || typeof shortcut.url !== "string") return;
      if (!shortcut.name.trim() || !shortcut.url.trim()) return;
      var row = {
        name: shortcut.name,
        url: shortcut.url,
        glyph: typeof shortcut.glyph === "string" ? shortcut.glyph : ""
      };
      if (shortcut.custom === true) custom.push(row);
      else configured.push(row);
    });
    return { custom: custom, configured: configured };
  }

  /* Which keys leave the settings page. The TV remote's back buttons always
   * do, but Backspace is also "delete a character" while typing, so it only
   * leaves the page when focus is not in a text field. */
  var BACK_KEYS = ["Escape", "Backspace", "GoBack", "BrowserBack", "Back"];

  function leavesPage(key, activeTagName) {
    if (BACK_KEYS.indexOf(key) < 0) return false;
    if (key !== "Backspace") return true;
    return activeTagName !== "INPUT" && activeTagName !== "TEXTAREA";
  }

  /* The launcher draws installed TV apps first, then config shortcuts, then
   * user-added web apps. Each row carries the badge the settings page shows so
   * a user can tell the three sources apart. */
  function tileRows(tvApps, shortcuts) {
    var rows = [];
    (tvApps || []).forEach(function (app) {
      if (!app || typeof app.name !== "string" || !app.name.trim()) return;
      rows.push({ label: app.name, kind: "tv", badge: "TV app", url: "", glyph: "" });
    });
    var parts = partition(shortcuts);
    parts.configured.forEach(function (shortcut) {
      rows.push({ label: shortcut.name, kind: "configured", badge: "Configured",
                  url: shortcut.url, glyph: shortcut.glyph });
    });
    parts.custom.forEach(function (shortcut) {
      rows.push({ label: shortcut.name, kind: "web", badge: "Web app",
                  url: shortcut.url, glyph: shortcut.glyph });
    });
    return rows;
  }

  return {
    NAME_MAX: NAME_MAX,
    URL_MAX: URL_MAX,
    GLYPH_MAX: GLYPH_MAX,
    validateUrl: validateUrl,
    validateDraft: validateDraft,
    partition: partition,
    leavesPage: leavesPage,
    tileRows: tileRows
  };
}));
