// axact <pid> <x> <y> <action> <count> <interval>: performs an AX action
// (AXIncrement, AXDecrement, AXPress, AXShowMenu) or "set=<text>" on the
// element at a point, count times; prints the value after each.
import ApplicationServices
import Foundation
let a = CommandLine.arguments
guard a.count >= 7 else { print("usage: axact <pid> <x> <y> <action|set=text> <count> <interval>"); exit(2) }
let pid = pid_t(Int32(a[1])!)
let app = AXUIElementCreateApplication(pid)
var el: AXUIElement?
guard AXUIElementCopyElementAtPosition(app, Float(a[2])!, Float(a[3])!, &el) == .success, let e = el else { print("no element"); exit(1) }
var title: CFTypeRef?
AXUIElementCopyAttributeValue(e, kAXTitleAttribute as CFString, &title)
print("element", (title as? String) ?? "?")
let count = Int(a[5])!, step = Double(a[6])!
for i in 0..<count {
  let r: AXError
  if a[4].hasPrefix("set=") {
    r = AXUIElementSetAttributeValue(e, kAXValueAttribute as CFString, String(a[4].dropFirst(4)) as CFString)
  } else {
    r = AXUIElementPerformAction(e, a[4] as CFString)
  }
  var v: CFTypeRef?
  AXUIElementCopyAttributeValue(e, kAXValueAttribute as CFString, &v)
  print(i, r.rawValue, v.map { "\($0)" } ?? "nil")
  if i + 1 < count { Thread.sleep(forTimeInterval: step) }
}
