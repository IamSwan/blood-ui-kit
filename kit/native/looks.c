// What the system wants of a window where Blood has no call for it: 1 light, 16 no animation.
#include <stdint.h>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
uint32_t buk_looks(void) {
    uint32_t looks = 1;
    CFPreferencesAppSynchronize(kCFPreferencesAnyApplication);
    CFPropertyListRef style = CFPreferencesCopyAppValue(CFSTR("AppleInterfaceStyle"), kCFPreferencesAnyApplication);
    if (style) {
        if (CFGetTypeID(style) == CFStringGetTypeID() && CFStringCompare(style, CFSTR("Dark"), kCFCompareCaseInsensitive) == kCFCompareEqualTo) looks = 0;
        CFRelease(style);
    }
    CFPreferencesAppSynchronize(CFSTR("com.apple.universalaccess"));
    if (CFPreferencesGetAppBooleanValue(CFSTR("reduceMotion"), CFSTR("com.apple.universalaccess"), nullptr)) looks |= 16;
    return looks;
}
#else
uint32_t buk_looks(void) { return 0; }
#endif
