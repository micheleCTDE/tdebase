/*
 * X11 lifecycle regression test for KPixmapServer.
 * Run only against a disposable X server.
 */

#include <tqt.h>
#include <tdeapplication.h>
#include <tdecmdlineargs.h>
#include <tqpixmap.h>

#include <X11/Xlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#include "../pixmapserver.h"

static Display *requestorDisplay;
static TDEApplication *application;
static int failures = 0;
static unsigned int testNumber = 0;

static int ignoreExpectedXError(Display *, XErrorEvent *event)
{
    return event->error_code == BadDrawable || event->error_code == BadWindow;
}

static bool pixmapExists(Pixmap pixmap)
{
    XSetErrorHandler(ignoreExpectedXError);
    Window root;
    int x, y;
    unsigned int width, height, border, depth;
    Status status = XGetGeometry(tqt_xdisplay(), pixmap, &root, &x, &y,
				  &width, &height, &border, &depth);
    XSync(tqt_xdisplay(), False);
    return status != 0;
}

static bool waitForNotify(Window window, Atom property, bool expectProperty)
{
    const int maxIterations = 4000;
    for (int i = 0; i < maxIterations; ++i)
    {
	application->processEvents();
	while (XPending(requestorDisplay))
	{
	    XEvent event;
	    XNextEvent(requestorDisplay, &event);
	    if (event.type == SelectionNotify && event.xselection.requestor == window)
	    {
		if (expectProperty && event.xselection.property == property)
		    return true;
		if (!expectProperty && event.xselection.property == None)
		    return true;
		return false;
	    }
	}
	usleep(1000);
    }
    return false;
}

static void pumpServer()
{
    XSync(tqt_xdisplay(), False);
    for (int i = 0; i < 8; ++i)
	application->processEvents();
    XSync(tqt_xdisplay(), False);
    application->processEvents();
}

static void check(bool condition, const char *name)
{
    ++testNumber;
    std::printf("%s test=%u name=%s\n", condition ? "PASS" : "FAIL",
		testNumber, name);
    std::fflush(stdout);
    if (!condition)
	++failures;
}

static Pixmap createSharedPixmap(KPixmapServer &server, const char *name)
{
    TQPixmap *pixmap = new TQPixmap(32, 32);
    pixmap->fill(0xff336699);
    Pixmap handle = static_cast<Pixmap>(pixmap->handle());
    server.add(name, pixmap, true);
    XSync(tqt_xdisplay(), False);
    return handle;
}

static Atom selectionFor(const char *name)
{
    char atomName[256];
    std::snprintf(atomName, sizeof(atomName), "KDESHPIXMAP:%s", name);
    return XInternAtom(requestorDisplay, atomName, False);
}

static bool convert(Window window, Atom selection, Atom property)
{
    Atom target = XInternAtom(requestorDisplay, "PIXMAP", False);
    XConvertSelection(requestorDisplay, selection, target, property, window,
		      CurrentTime);
    XFlush(requestorDisplay);
    return waitForNotify(window, property, true);
}

static Window createRequestor()
{
    int screen = DefaultScreen(requestorDisplay);
    Window window = XCreateSimpleWindow(requestorDisplay,
	RootWindow(requestorDisplay, screen), 1, 1, 8, 8, 0, 0, 0);
    XMapWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    return window;
}

static Atom propertyAtom(const char *name)
{
    return XInternAtom(requestorDisplay, name, False);
}

static void deleteProperty(Window window, Atom property)
{
    XDeleteProperty(requestorDisplay, window, property);
    XSync(requestorDisplay, False);
    pumpServer();
}

static void testNormalDelete(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleNormal");
    Window window = createRequestor();
    Atom property = propertyAtom("LIFECYCLE_NORMAL");
    bool converted = convert(window, selectionFor("LifecycleNormal"), property);
    server.remove("LifecycleNormal");
    check(converted && pixmapExists(handle), "normal-delete-held-until-delete");
    deleteProperty(window, property);
    check(!pixmapExists(handle), "normal-delete-releases-last-reference");
    XDestroyWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    pumpServer();
}

static void testDeleteBeforeRemove(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleDeleteFirst");
    Window window = createRequestor();
    Atom property = propertyAtom("LIFECYCLE_DELETE_FIRST");
    bool converted = convert(window, selectionFor("LifecycleDeleteFirst"), property);
    deleteProperty(window, property);
    bool heldByOwner = pixmapExists(handle);
    server.remove("LifecycleDeleteFirst");
    check(converted && heldByOwner && !pixmapExists(handle),
	  "remove-after-last-client-reference");
    XDestroyWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    pumpServer();
}

static void testDestroyBeforeDelete(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleDestroy");
    Window window = createRequestor();
    Atom property = propertyAtom("LIFECYCLE_DESTROY");
    bool converted = convert(window, selectionFor("LifecycleDestroy"), property);
    XDestroyWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    pumpServer();
    server.remove("LifecycleDestroy");
    XSync(tqt_xdisplay(), False);
    check(converted && !pixmapExists(handle), "destroy-before-delete-releases-reference");
}

static void testDestroyBeforeRequestHandling(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleEarlyDestroy");
    Window window = createRequestor();
    Atom selection = selectionFor("LifecycleEarlyDestroy");
    Atom target = XInternAtom(requestorDisplay, "PIXMAP", False);
    Atom property = propertyAtom("LIFECYCLE_EARLY_DESTROY");
    XConvertSelection(requestorDisplay, selection, target, property, window,
		      CurrentTime);
    XDestroyWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    pumpServer();
    server.remove("LifecycleEarlyDestroy");
    check(!pixmapExists(handle), "requestor-destroyed-before-selection-handling");
}

static void testDestroyAfterDelete(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleDeleteDestroy");
    Window window = createRequestor();
    Atom property = propertyAtom("LIFECYCLE_DELETE_DESTROY");
    bool converted = convert(window, selectionFor("LifecycleDeleteDestroy"), property);
    deleteProperty(window, property);
    XDestroyWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    pumpServer();
    server.remove("LifecycleDeleteDestroy");
    check(converted && !pixmapExists(handle), "destroy-after-delete-no-double-release");
}

static void testMultipleProperties(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleProperties");
    Window window = createRequestor();
    XSelectInput(tqt_xdisplay(), window, EnterWindowMask);
    XSync(tqt_xdisplay(), False);
    Atom selection = selectionFor("LifecycleProperties");
    Atom first = propertyAtom("LIFECYCLE_PROPERTY_A");
    Atom second = propertyAtom("LIFECYCLE_PROPERTY_B");
    bool firstOk = convert(window, selection, first);
    bool secondOk = convert(window, selection, second);
    XWindowAttributes attributes;
    bool maskPreserved = XGetWindowAttributes(tqt_xdisplay(), window, &attributes)
	&& (attributes.your_event_mask & EnterWindowMask);
    check(maskPreserved, "existing-requestor-event-mask-preserved");
    server.remove("LifecycleProperties");
    bool held = pixmapExists(handle);
    deleteProperty(window, first);
    bool heldAfterFirst = pixmapExists(handle);
    deleteProperty(window, second);
	check(firstOk && secondOk && maskPreserved && held && heldAfterFirst
		&& !pixmapExists(handle),
	  "multiple-properties-same-requestor");
    XDestroyWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    pumpServer();
}

static void testSamePropertyAcrossWindows(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleWindows");
    Window firstWindow = createRequestor();
    Window secondWindow = createRequestor();
    Atom selection = selectionFor("LifecycleWindows");
    Atom property = propertyAtom("LIFECYCLE_SAME_PROPERTY");
    bool firstOk = convert(firstWindow, selection, property);
    bool secondOk = convert(secondWindow, selection, property);
    server.remove("LifecycleWindows");
    bool held = pixmapExists(handle);
    deleteProperty(firstWindow, property);
    bool heldAfterFirst = pixmapExists(handle);
    deleteProperty(secondWindow, property);
    bool released = !pixmapExists(handle);
    check(firstOk && secondOk && held && heldAfterFirst && released,
	  "same-property-distinct-requestor-windows");
    XDestroyWindow(requestorDisplay, firstWindow);
    XDestroyWindow(requestorDisplay, secondWindow);
    XSync(requestorDisplay, False);
    pumpServer();
}

static void sendLateSyntheticEvents(Window window, Atom property)
{
    XEvent event;
    std::memset(&event, 0, sizeof(event));
    event.xproperty.type = PropertyNotify;
    event.xproperty.display = requestorDisplay;
    event.xproperty.window = window;
    event.xproperty.atom = property;
    event.xproperty.time = CurrentTime;
    event.xproperty.state = PropertyDelete;
    XSendEvent(requestorDisplay, window, False, PropertyChangeMask, &event);

    std::memset(&event, 0, sizeof(event));
    event.xdestroywindow.type = DestroyNotify;
    event.xdestroywindow.display = requestorDisplay;
    event.xdestroywindow.event = window;
    event.xdestroywindow.window = window;
    XSendEvent(requestorDisplay, window, False, StructureNotifyMask, &event);
    XSync(requestorDisplay, False);
    pumpServer();
}

static void testSyntheticLateEvents(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleLate");
    Window window = createRequestor();
    Atom property = propertyAtom("LIFECYCLE_LATE");
    bool converted = convert(window, selectionFor("LifecycleLate"), property);
    sendLateSyntheticEvents(window, property);
    server.remove("LifecycleLate");
    bool held = pixmapExists(handle);
    deleteProperty(window, property);
    check(converted && held && !pixmapExists(handle),
	  "synthetic-late-events-do-not-release-real-reference");
    XDestroyWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    pumpServer();
}

static void testRepeatedPropertyConversion(KPixmapServer &server)
{
    Pixmap handle = createSharedPixmap(server, "LifecycleRepeat");
    Window window = createRequestor();
    Atom selection = selectionFor("LifecycleRepeat");
    Atom property = propertyAtom("LIFECYCLE_REPEAT");
    bool firstOk = convert(window, selection, property);
    deleteProperty(window, property);
    bool secondOk = convert(window, selection, property);
    pumpServer();
    server.remove("LifecycleRepeat");
    bool held = pixmapExists(handle);
    deleteProperty(window, property);
    check(firstOk && secondOk && held && !pixmapExists(handle),
	  "repeated-property-newvalue-is-not-delete");
    XDestroyWindow(requestorDisplay, window);
    XSync(requestorDisplay, False);
    pumpServer();
}

int main(int argc, char **argv)
{
    TDECmdLineArgs::init(argc, argv, "kpixmapserver-lifecycle-test",
			 "KPixmapServer lifecycle test", "Isolated X11 test", "1");
    TDEApplication app(true, true, false);
    application = &app;
    requestorDisplay = XOpenDisplay(0);
    if (!requestorDisplay)
    {
	std::fprintf(stderr, "Could not open requestor display\n");
	return 2;
    }

    Pixmap shutdownPixmap = 0;
    {
	KPixmapServer server;
	testNormalDelete(server);
	testDeleteBeforeRemove(server);
	testDestroyBeforeDelete(server);
	testDestroyBeforeRequestHandling(server);
	testDestroyAfterDelete(server);
	testMultipleProperties(server);
	testSamePropertyAcrossWindows(server);
	testSyntheticLateEvents(server);
	testRepeatedPropertyConversion(server);

	// Keep one active request until server destruction to verify owner cleanup.
	shutdownPixmap = createSharedPixmap(server, "LifecycleShutdown");
	Window window = createRequestor();
	Atom property = propertyAtom("LIFECYCLE_SHUTDOWN");
	check(convert(window, selectionFor("LifecycleShutdown"), property),
	      "shutdown-pending-request-created");
    }
    XSync(tqt_xdisplay(), False);
    check(!pixmapExists(shutdownPixmap), "server-shutdown-frees-pixmap");

    XCloseDisplay(requestorDisplay);
    std::printf("SUMMARY tests=%u failures=%d\n", testNumber, failures);
    return failures ? 1 : 0;
}
