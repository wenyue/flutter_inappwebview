#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_CONTROLLER_USAGE_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_CONTROLLER_USAGE_H_

namespace flutter_inappwebview_plugin
{
  // Accessed on the WebView2 apartment. A native creation attempt may start a
  // browser process even when it never delivers a usable controller.
  class ControllerUsage
  {
  public:
    bool unused() const { return state_ == State::unused; }

    bool begin(bool staticDocument)
    {
      if (!unused()) {
        return state_ == State::ordinary && !staticDocument;
      }
      state_ = staticDocument ? State::staticDocument : State::ordinary;
      return true;
    }

    // A successful retirement must also reject a delayed platform-view creation.
    bool retire()
    {
      if (unused()) {
        state_ = State::retired;
      }
      return state_ == State::retired;
    }

  private:
    enum class State { unused, ordinary, staticDocument, retired };
    State state_ = State::unused;
  };
}
#endif // FLUTTER_INAPPWEBVIEW_PLUGIN_CONTROLLER_USAGE_H_
