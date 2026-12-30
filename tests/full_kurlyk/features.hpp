#pragma once

// Included after each translation unit's own public entry point.
#if !KURLYK_HTTP_SUPPORT || KURLYK_AUTO_INIT
#  error The application must own one HTTP runtime
#endif
#ifdef EXPECT_HTTP_ONLY
#  if KURLYK_WEBSOCKET_SUPPORT || KURLYK_AUTH_SUPPORT || KURLYK_OAUTH_SUPPORT
#    error Unexpected full-client settings in the HTTP-only package
#  endif
#elif !KURLYK_WEBSOCKET_SUPPORT || !KURLYK_AUTH_SUPPORT || !KURLYK_OAUTH_SUPPORT
#  error Full host features must survive RateWeaver integration
#endif
