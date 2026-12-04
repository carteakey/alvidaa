/* A Vue 2 keep-alive view of frames from the actual ArcGlass renderer. The
 * host owns route selection and stock fallback. The consumer needs only CSS
 * background images and image load events; it never creates a canvas. */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory;
  else root.ArcGlassRenderedHome = factory;
}(this, function renderedHome(openSource) {
  'use strict';
  var keys = { ArrowLeft:0, ArrowRight:1, ArrowUp:2, ArrowDown:3, Enter:4, Escape:5, Backspace:5 };
  return {
    name: 'ArcGlassRenderedHome',
    props: { homeActive: { type:Boolean, default:false } },
    data: function () { return { frameUrl:'' }; },
    created: function () {
      this._inHome = false;
      this._presenting = false;
      this._generation = 0;
      this._source = null;
      this._pendingFrame = null;
      this._displayFrame = null;
      this._failed = false;
    },
    mounted: function () {
      var vm = this;
      this._doc = this.$el.ownerDocument;
      this._visibility = function () { vm.syncHome(); };
      this._doc.addEventListener('visibilitychange', this._visibility);
      this._inHome = true;
      try {
        this._source = openSource(this.offerFrame, this.sourceFailed);
        if (!this._source) this.sourceFailed('Renderer unavailable');
      } catch (error) { this.sourceFailed(error); }
      this.syncHome();
    },
    activated: function () { this._inHome = true; this.syncHome(); },
    deactivated: function () { this._inHome = false; this.syncHome(); },
    beforeDestroy: function () {
      this._inHome = false;
      this.syncHome();
      if (this._doc) this._doc.removeEventListener('visibilitychange', this._visibility);
      if (this._source) this._source.close();
      this._source = null;
      if (this._displayFrame) this._displayFrame.release();
      this._displayFrame = null;
    },
    watch: { homeActive: function () { this.syncHome(); } },
    methods: {
      syncHome: function () {
        if (!this._source || !this._doc) return;
        var active = this._inHome && this.homeActive && !this._doc.hidden && !this._failed;
        if (active === this._presenting) return;
        this._presenting = active;
        this._generation++;
        if (this._pendingFrame) this._pendingFrame.cancel();
        if (!this._source.present(active) && active) {
          this.sourceFailed('Renderer declined Home activation');
          return;
        }
        if (active) this.focusHome();
      },
      focusHome: function () {
        var focus = this._doc.activeElement;
        if (this._presenting && (!focus || focus === this._doc.body ||
            focus === this._doc.documentElement || focus === this.$el)) this.$el.focus();
      },
      sourceFailed: function (reason) {
        if (this._failed) return;
        this._failed = true;
        this.syncHome();
        this.$emit('unavailable', String(reason));
      },
      handleKey: function (event) {
        if (!this._presenting || this._doc.hidden || this._doc.activeElement !== this.$el ||
            event.target !== this.$el || event.defaultPrevented || event.isComposing ||
            event.altKey || event.ctrlKey || event.metaKey || event.shiftKey) return;
        if (!Object.prototype.hasOwnProperty.call(keys, event.key)) return;
        // A TV host owns HOME and INPUT even while this view is selected.
        if (this._source.key(keys[event.key])) {
          event.preventDefault();
          event.stopPropagation();
        }
      },
      offerFrame: function (frame, done) {
        var vm = this, generation = this._generation;
        if (!this._presenting || this._pendingFrame) { frame.release(); done(); return; }
        var image = this._doc.createElement('img'), settled = false;
        function finish(use) {
          if (settled) return;
          settled = true;
          image.onload = image.onerror = null;
          vm._pendingFrame = null;
          if (!use || !vm._presenting || generation !== vm._generation) {
            frame.release(); done(); return;
          }
          var previous = vm._displayFrame;
          vm._displayFrame = frame;
          vm.frameUrl = frame.url;
          vm.$nextTick(function () {
            if (previous) previous.release();
            done();
          });
        }
        this._pendingFrame = { cancel:function () { finish(false); } };
        image.onload = function () { finish(true); };
        image.onerror = function () { vm.sourceFailed('Home image decode failed'); finish(false); };
        image.src = frame.url;
      }
    },
    render: function (h) {
      return h('div', {attrs:{tabindex:'-1',role:'group','aria-label':'ArcGlass Home'},
        on:{keydown:this.handleKey}, style:{position:'absolute',top:'0',right:'0',bottom:'0',left:'0',
          outline:'none',backgroundColor:'#08090c',backgroundSize:'100% 100%',
          backgroundRepeat:'no-repeat',backgroundImage:this.frameUrl ? 'url(' + JSON.stringify(this.frameUrl) + ')' : 'none'}});
    }
  };
}));
