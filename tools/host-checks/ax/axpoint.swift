// axpoint <pid> <x> <y> <seconds> <interval> [ready-file]: the value and
// description of the element at a screen point, read straight through the
// accessibility API every <interval> seconds for <seconds>. If a ready-file is
// given, it is created once the element is found, so a script can start the
// host's playback then.
import ApplicationServices
import Foundation
let a = CommandLine.arguments
guard a.count >= 6 else { print("usage: axpoint <pid> <x> <y> <seconds> <interval> [ready-file]"); exit(2) }
let pid = pid_t(Int32(a[1])!)
let x = Float(a[2])!, y = Float(a[3])!
let secs = Double(a[4])!, step = Double(a[5])!
let app = AXUIElementCreateApplication(pid)
print("trusted", AXIsProcessTrusted())
var el: AXUIElement?
let err = AXUIElementCopyElementAtPosition(app, x, y, &el)
guard err == .success, let e = el else { print("no element", err.rawValue); exit(1) }
var title: CFTypeRef?
AXUIElementCopyAttributeValue(e, kAXTitleAttribute as CFString, &title)
print("element", (title as? String) ?? "?")
let t0 = Date()
if a.count > 6 { FileManager.default.createFile(atPath: a[6], contents: nil) }
while Date().timeIntervalSince(t0) < secs {
  var v: CFTypeRef?
  AXUIElementCopyAttributeValue(e, kAXValueAttribute as CFString, &v)
  var d: CFTypeRef?
  AXUIElementCopyAttributeValue(e, kAXDescriptionAttribute as CFString, &d)
  print(String(format: "%.2f", Date().timeIntervalSince(t0)), v.map { "\($0)" } ?? "nil", d.map { "| \($0)" } ?? "")
  Thread.sleep(forTimeInterval: step)
}
