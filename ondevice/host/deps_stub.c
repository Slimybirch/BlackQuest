// on-device build: nothing in it. linking it to SDL3 and the openxr loader is what puts them (and libc++_shared) in
// the apk, for the libmain.so the headset links to load beside
void blackquest_deps_stub(void) {}
