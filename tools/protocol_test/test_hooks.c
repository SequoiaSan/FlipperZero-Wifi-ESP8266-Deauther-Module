/* ------------------------------------------------------------------ *
 * Test hooks (host build only): drive the parser above from the test. *
 * ------------------------------------------------------------------ */
static DeauthApp th_app;
static DeauthModel th_model;
void* g_model_storage;

void th_reset(void) {
    memset(&th_app, 0, sizeof(th_app));
    memset(&th_model, 0, sizeof(th_model));
    g_model = &th_model;
}
void th_feed(const uint8_t* data, size_t len) {
    for(size_t i = 0; i < len; i++) deauth_parse_byte(&th_app, data[i]);
}
void th_feed_handshake(const char* text) {
    for(const char* p = text; *p; p++) deauth_parse_handshake_byte(&th_app, (uint8_t)*p);
}
const uint8_t* th_screen(void) { return th_model.screen; }
int th_screen_valid(void) { return th_model.screen_valid ? 1 : 0; }
uint32_t th_frames(void) { return th_app.frames; }
uint32_t th_errors(void) { return th_app.frame_errors; }
int th_state(void) { return (int)th_app.state; }
int th_handshake_done(void) { return th_app.handshake_done ? 1 : 0; }
int th_state_active(void) { return (int)DeauthStateModuleActive; }
int th_state_outdated(void) { return (int)DeauthStateModuleOutdated; }
