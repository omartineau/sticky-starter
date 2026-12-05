#include "bridge_url.h"
#include <cassert>
int main() {
    for (const char *candidate : {"http://192.168.1.10:8090/", "https://example.com", "http://[::1]:8090"}) {
        std::string url(candidate);
        assert(app_config::normalize_bridge_url(url));
        assert(url.back() != '/');
    }
    for (const char *candidate : {"", "http://", "file:///tmp/x", "https://a@b", "http://a/x", "http://a?x", "http://a#x", "http://a\\b", "http://a\nb", "http://a:0", "http://a:65536", "http://a:abc", "http://:8090", "http://a:"}) {
        std::string url(candidate);
        assert(!app_config::normalize_bridge_url(url));
    }
}
