#include "../in_app_webview/static_document_policy.h"
#include "../webview_environment/controller_usage.h"

#include <cstdlib>
#include <iostream>

using flutter_inappwebview_plugin::StaticDocumentPolicy;

static void check(bool value, int line)
{
  if (!value) {
    std::cerr << "Static document policy failure at line " << line << '\n';
    std::exit(EXIT_FAILURE);
  }
}

#define CHECK_POLICY(value) check((value), __LINE__)

int main()
{
  using flutter_inappwebview_plugin::ControllerUsage;
  ControllerUsage rejected;
  CHECK_POLICY(rejected.retire() && rejected.retire());
  CHECK_POLICY(!rejected.begin(true) && !rejected.begin(false));

  ControllerUsage pending;
  CHECK_POLICY(pending.begin(true));
  CHECK_POLICY(!pending.retire() && !pending.begin(true) && !pending.begin(false));

  ControllerUsage ordinary;
  CHECK_POLICY(ordinary.begin(false) && ordinary.begin(false));
  CHECK_POLICY(!ordinary.retire() && !ordinary.begin(true));
  CHECK_POLICY(ordinary.begin(false));

  const std::string origin = "http://127.0.0.1:54321";
  const std::string url = origin + "/web/index.html";
  for (const auto& invalid : { "http://127.0.0.1", "http://127.0.0.1:0", "http://127.0.0.1:012",
    "http://127.0.0.1:65536", "http://127.0.0.1:-1", "https://127.0.0.1:54321",
    "http://localhost:54321", "http://127.0.0.1:1234@host", "http://127.0.0.1:1234.evil" }) {
    CHECK_POLICY(!StaticDocumentPolicy::validEntry(invalid, std::string(invalid) + "/index.html"));
  }
  for (const auto& path : { "", "/", "/a?b", "/a#b", "/a\\b", "/a b", "/a\nb", "0/index.html" }) {
    CHECK_POLICY(!StaticDocumentPolicy::validEntry(origin, origin + path));
  }
  CHECK_POLICY(!StaticDocumentPolicy::validEntry(origin, url + std::string(1, '\0')));
  CHECK_POLICY(StaticDocumentPolicy::validEntry(origin, url));

  StaticDocumentPolicy policy;
  CHECK_POLICY(!policy.arm(url, "GET"));
  CHECK_POLICY(!policy.allowRequest(url, "GET", true));
  CHECK_POLICY(!policy.acceptsMessage("", ""));
  CHECK_POLICY(policy.prepare(origin, url));
  CHECK_POLICY(!policy.prepare(origin, url));
  CHECK_POLICY(!policy.arm(url, "POST"));
  CHECK_POLICY(!policy.arm(url + "/other", "GET"));
  CHECK_POLICY(policy.arm(url, "GET"));
  CHECK_POLICY(!policy.arm(url, "GET"));
  CHECK_POLICY(!policy.acceptsMessage(url, url));
  CHECK_POLICY(policy.navigate(url, false, 42));
  CHECK_POLICY(!policy.navigate(url, false, 43));
  CHECK_POLICY(!policy.navigate(url, true, 42));
  CHECK_POLICY(!policy.acceptsMessage(url, url));
  CHECK_POLICY(policy.allowRequest(url, "GET", true));
  CHECK_POLICY(!policy.allowRequest(url, "GET", true));
  CHECK_POLICY(!policy.allowRequest(origin + "/frame.html", "GET", true));
  CHECK_POLICY(!policy.allowRequest(origin + "/app.js", "POST", false));
  CHECK_POLICY(!policy.allowRequest(origin + "1/app.js", "GET", false));
  CHECK_POLICY(!policy.allowRequest("file:///app.js", "GET", false));
  CHECK_POLICY(policy.allowRequest(origin + "/app.js", "GET", false));
  CHECK_POLICY(policy.commit(url, 42));
  CHECK_POLICY(policy.acceptsMessage(url, url));
  CHECK_POLICY(!policy.navigate(url, false, 44));
  CHECK_POLICY(!policy.navigate(origin + "/next.html", false, 45));
  CHECK_POLICY(!policy.navigate("https://example.com/", false, 46));
  CHECK_POLICY(policy.acceptsMessage(url, url));
  CHECK_POLICY(!policy.acceptsMessage("", url));
  CHECK_POLICY(!policy.acceptsMessage(url, ""));
  CHECK_POLICY(!policy.acceptsMessage(origin + "/other", url));
  CHECK_POLICY(!policy.acceptsMessage(url, url + "#other"));
  policy.revoke();
  CHECK_POLICY(!policy.acceptsMessage(url, url));
  CHECK_POLICY(!policy.allowRequest(url, "GET", false));
  CHECK_POLICY(!policy.arm(url, "GET"));
  CHECK_POLICY(!policy.prepare(origin, url));

  StaticDocumentPolicy replaced;
  CHECK_POLICY(replaced.prepare(origin, url) && replaced.arm(url, "GET"));
  CHECK_POLICY(replaced.navigate(url, false, 42) && replaced.allowRequest(url, "GET", true));
  CHECK_POLICY(!replaced.commit(url, 43));
  CHECK_POLICY(!replaced.acceptsMessage(url, url));

  StaticDocumentPolicy missingRequest;
  CHECK_POLICY(missingRequest.prepare(origin, url) && missingRequest.arm(url, "GET"));
  CHECK_POLICY(missingRequest.navigate(url, false, 42));
  CHECK_POLICY(!missingRequest.commit(url, 42));
  CHECK_POLICY(!missingRequest.acceptsMessage(url, url));

  StaticDocumentPolicy redirected;
  CHECK_POLICY(redirected.prepare(origin, url) && redirected.arm(url, "GET"));
  CHECK_POLICY(!redirected.navigate(url, true, 123));
  CHECK_POLICY(!redirected.navigate(url, false, 123));
}
