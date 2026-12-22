// axpress <pid> <window substring> <title> [action|set=text]: the first element with that
// title (or description) in the matching windows, searched depth first; acts on it.
import ApplicationServices
import Foundation
let a = CommandLine.arguments
guard a.count >= 4 else { print("usage: axpress <pid> <window|*> <title> [action|set=text|get]"); exit(2) }
let app = AXUIElementCreateApplication(pid_t(Int32(a[1])!))
let want = a[2], title = a[3], action = a.count > 4 ? a[4] : "AXPress"
func attr(_ e: AXUIElement, _ n: String) -> CFTypeRef? { var v: CFTypeRef?; AXUIElementCopyAttributeValue(e, n as CFString, &v); return v }
func str(_ e: AXUIElement, _ n: String) -> String { if let v = attr(e, n) { return "\(v)" }; return "" }
func find(_ e: AXUIElement, _ d: Int) -> AXUIElement? {
  if d > 0 && (str(e, kAXTitleAttribute) == title || str(e, kAXDescriptionAttribute) == title) { return e }
  if d > 12 { return nil }
  if let kids = attr(e, kAXChildrenAttribute) as? [AXUIElement] { for k in kids { if let r = find(k, d + 1) { return r } } }
  return nil
}
guard let wins = attr(app, kAXWindowsAttribute) as? [AXUIElement] else { print("no windows"); exit(1) }
for w in wins where want == "*" || str(w, kAXTitleAttribute).contains(want) {
  if let e = find(w, 0) {
    let r: AXError
    if action.hasPrefix("set=") { r = AXUIElementSetAttributeValue(e, kAXValueAttribute as CFString, String(action.dropFirst(4)) as CFString) }
    else if action == "get" { print(str(e, kAXValueAttribute), "|", str(e, kAXDescriptionAttribute)); exit(0) }
    else { r = AXUIElementPerformAction(e, action as CFString) }
    print("ok", r.rawValue, str(e, kAXValueAttribute))
    exit(0)
  }
}
print("not found:", title); exit(2)
