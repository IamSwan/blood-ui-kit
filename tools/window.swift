// For unix-window.sh: where the window of a process is, a click in it, a drag, a colour of a picture of the screen, closing
// it, what a screen reader finds in it, and its icon in the menu bar.
import AppKit

let a = CommandLine.arguments
let pid = Int32(a[1])!
let what = a.count > 2 ? a[2] : ""

func read(_ e: AXUIElement, _ name: String) -> AnyObject? {
    var v: AnyObject?
    return AXUIElementCopyAttributeValue(e, name as CFString, &v) == .success ? v : nil
}
func inside(_ e: AXUIElement) -> [AXUIElement] { read(e, kAXChildrenAttribute) as? [AXUIElement] ?? [] }
func text(_ e: AXUIElement, _ name: String) -> String { read(e, name).map { "\($0)" } ?? "" }
let app = AXUIElementCreateApplication(pid)

// tray: what the icon says and its items. tray <item>: opens the menu and chooses it.
if what == "tray" {
    guard let bar = read(app, "AXExtrasMenuBar"), let icon = inside(bar as! AXUIElement).first else { print("no icon"); exit(1) }
    if a.count == 3 {
        print(text(icon, kAXDescriptionAttribute), "|", text(icon, kAXHelpAttribute))
        exit(0)
    }
    // It answers only when the menu is closed again.
    DispatchQueue.global().async { AXUIElementPerformAction(icon, kAXPressAction as CFString) }
    sleep(1)
    guard let menu = inside(icon).first else { print("no menu"); exit(1) }
    let items = inside(menu)
    print(items.map { text($0, kAXTitleAttribute) })
    guard let item = items.first(where: { text($0, kAXTitleAttribute) == a[3] }) else { exit(1) }
    if a.count > 4 { sleep(UInt32(a[4])!) }
    exit(AXUIElementPerformAction(item, kAXPressAction as CFString) == .success ? 0 : 1)
}
// tree: role, name and value of all there is in the window. press <name>: presses the one of that name.
if what == "tree" || what == "press" {
    guard let windows = read(app, kAXWindowsAttribute) as? [AXUIElement], let first = windows.first else { print("no window"); exit(1) }
    func walk(_ e: AXUIElement, _ depth: Int) {
        let name = [text(e, kAXTitleAttribute), text(e, kAXDescriptionAttribute)].first { $0 != "" } ?? ""
        if what == "tree" { print(String(repeating: "  ", count: depth) + text(e, kAXRoleAttribute), "\"\(name)\"", text(e, kAXValueAttribute)) }
        if what == "press" && name == a[3] { exit(AXUIElementPerformAction(e, kAXPressAction as CFString) == .success ? 0 : 1) }
        for c in inside(e) { walk(c, depth + 1) }
    }
    walk(first, 0)
    exit(what == "tree" ? 0 : 1)
}
let all = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as! [[String: Any]]
guard let w = all.first(where: { ($0["kCGWindowOwnerPID"] as! Int32) == pid && ($0["kCGWindowLayer"] as! Int) == 0 }) else {
    print("no window")
    exit(1)
}
let r = CGRect(dictionaryRepresentation: w["kCGWindowBounds"] as! CFDictionary)!
func send(_ e: CGEvent?) {
    e!.post(tap: .cghidEventTap)
    usleep(80_000)
}

switch what {
case "click":
    let at = CGPoint(x: r.minX + Double(a[3])!, y: r.minY + Double(a[4])!)
    for kind in [CGEventType.mouseMoved, .leftMouseDown, .leftMouseUp] {
        send(CGEvent(mouseEventSource: nil, mouseType: kind, mouseCursorPosition: at, mouseButton: .left))
    }
case "drag":
    let from = CGPoint(x: r.minX + Double(a[3])!, y: r.minY + Double(a[4])!)
    send(CGEvent(mouseEventSource: nil, mouseType: .mouseMoved, mouseCursorPosition: from, mouseButton: .left))
    send(CGEvent(mouseEventSource: nil, mouseType: .leftMouseDown, mouseCursorPosition: from, mouseButton: .left))
    for i in 1...10 {
        let at = CGPoint(x: from.x + Double(i) * 3, y: from.y + Double(i) * 2)
        send(CGEvent(mouseEventSource: nil, mouseType: .leftMouseDragged, mouseCursorPosition: at, mouseButton: .left))
    }
    send(CGEvent(mouseEventSource: nil, mouseType: .leftMouseUp, mouseCursorPosition: CGPoint(x: from.x + 30, y: from.y + 20), mouseButton: .left))
case "close":
    // Command and W.
    for down in [true, false] {
        let e = CGEvent(keyboardEventSource: nil, virtualKey: 13, keyDown: down)
        e?.flags = .maskCommand
        send(e)
    }
case "pixel":
    let picture = NSBitmapImageRep(data: try! Data(contentsOf: URL(fileURLWithPath: a[3])))!
    let scale = Double(picture.pixelsWide) / CGDisplayBounds(CGMainDisplayID()).width
    let c = picture.colorAt(x: Int((r.minX + Double(a[4])!) * scale), y: Int((r.minY + Double(a[5])!) * scale))!
    print(Int(c.redComponent * 255), Int(c.greenComponent * 255), Int(c.blueComponent * 255))
default:
    print(r, "accessibility:", AXIsProcessTrusted())
}
