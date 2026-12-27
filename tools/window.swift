// For unix-window.sh: where the window of a process is, a click in it, a drag, a colour of a picture of the screen, and closing it.
import AppKit

let a = CommandLine.arguments
let pid = Int32(a[1])!
let all = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as! [[String: Any]]
guard let w = all.first(where: { ($0["kCGWindowOwnerPID"] as! Int32) == pid && ($0["kCGWindowLayer"] as! Int) == 0 }) else {
    print("no window")
    exit(1)
}
let r = CGRect(dictionaryRepresentation: w["kCGWindowBounds"] as! CFDictionary)!
let what = a.count > 2 ? a[2] : ""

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
