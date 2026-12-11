// cal_export.swift — write events from the Mac Calendar app to an .ics file for the iPod.
//
//   swift src/watchos/tools/cal_export.swift --list
//   swift src/watchos/tools/cal_export.swift [--calendar NAME]... [--from -30] [--to 365] [--out events.ics]
//
// The first run asks for Calendar access (System Settings > Privacy & Security > Calendars).
// --from/--to are days relative to today.  Repeating events are written as their individual
// occurrences in that range, so the watch shows them without needing RRULE support.
// Put the file on the iPod image with N31_ICS=<file> (03-install-shim.sh); NanoCalendar imports it.
import EventKit
import Foundation

var calendars: [String] = []
var fromDays = -30, toDays = 365
var out = "events.ics"
var listOnly = false
var args = CommandLine.arguments.dropFirst().makeIterator()
while let a = args.next() {
    switch a {
    case "--list": listOnly = true
    case "--calendar": if let v = args.next() { calendars.append(v) }
    case "--from": if let v = args.next(), let n = Int(v) { fromDays = n }
    case "--to": if let v = args.next(), let n = Int(v) { toDays = n }
    case "--out": if let v = args.next() { out = v }
    default:
        FileHandle.standardError.write("unknown argument \(a)\n".data(using: .utf8)!)
        exit(2)
    }
}

let store = EKEventStore()
let sem = DispatchSemaphore(value: 0)
var granted = false
if #available(macOS 14.0, *) {
    store.requestFullAccessToEvents { ok, _ in granted = ok; sem.signal() }
} else {
    store.requestAccess(to: .event) { ok, _ in granted = ok; sem.signal() }
}
sem.wait()
guard granted else {
    FileHandle.standardError.write("Calendar access was not granted. Allow it in System Settings > Privacy & Security > Calendars.\n".data(using: .utf8)!)
    exit(1)
}

let all = store.calendars(for: .event)
if listOnly {
    for c in all { print("\(c.title)\t(\(c.source.title))") }
    exit(0)
}
let chosen = calendars.isEmpty ? all : all.filter { calendars.contains($0.title) }
if chosen.isEmpty {
    FileHandle.standardError.write("No calendar matches. Use --list to see the names.\n".data(using: .utf8)!)
    exit(1)
}

let cal = Calendar.current
let start = cal.date(byAdding: .day, value: fromDays, to: cal.startOfDay(for: Date()))!
let end = cal.date(byAdding: .day, value: toDays, to: cal.startOfDay(for: Date()))!
// EventKit limits one predicate to four years; split the range into one-year pieces.
var events: [EKEvent] = []
var s = start
while s < end {
    let e = min(cal.date(byAdding: .year, value: 1, to: s)!, end)
    events += store.events(matching: store.predicateForEvents(withStart: s, end: e, calendars: chosen))
    s = e
}

func esc(_ t: String) -> String {
    t.replacingOccurrences(of: "\\", with: "\\\\").replacingOccurrences(of: ";", with: "\\;")
        .replacingOccurrences(of: ",", with: "\\,").replacingOccurrences(of: "\r\n", with: "\\n")
        .replacingOccurrences(of: "\n", with: "\\n")
}
// RFC 5545 3.1: lines longer than 75 octets are folded; never split a UTF-8 character.
func fold(_ line: String) -> String {
    var out = "", cur = 0
    for ch in line {
        let n = String(ch).utf8.count
        if cur + n > 75 { out += "\r\n "; cur = 1 }
        out.append(ch); cur += n
    }
    return out + "\r\n"
}
let utc = DateFormatter()
utc.locale = Locale(identifier: "en_US_POSIX"); utc.timeZone = TimeZone(identifier: "UTC")
utc.dateFormat = "yyyyMMdd'T'HHmmss'Z'"
let day = DateFormatter()
day.locale = Locale(identifier: "en_US_POSIX"); day.timeZone = TimeZone.current
day.dateFormat = "yyyyMMdd"

var ics = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//nano7-watchos//cal_export//EN\r\n"
var seen = Set<String>()
for ev in events {
    guard let sd = ev.startDate, let ed = ev.endDate else { continue }
    // one UID per occurrence: repeating events are expanded above
    let uid = "\(ev.calendarItemExternalIdentifier ?? ev.calendarItemIdentifier)-\(utc.string(from: sd))"
    if !seen.insert(uid).inserted { continue }
    ics += "BEGIN:VEVENT\r\n"
    ics += fold("UID:\(esc(uid))")
    ics += "DTSTAMP:\(utc.string(from: Date()))\r\n"
    if ev.isAllDay {
        ics += "DTSTART;VALUE=DATE:\(day.string(from: sd))\r\n"
        let endDay = cal.date(byAdding: .day, value: 1, to: cal.startOfDay(for: ed))!
        ics += "DTEND;VALUE=DATE:\(day.string(from: endDay))\r\n"
    } else {
        ics += "DTSTART:\(utc.string(from: sd))\r\nDTEND:\(utc.string(from: ed))\r\n"
    }
    ics += fold("SUMMARY:\(esc(ev.title ?? ""))")
    if let l = ev.location, !l.isEmpty { ics += fold("LOCATION:\(esc(l))") }
    if let n = ev.notes, !n.isEmpty { ics += fold("DESCRIPTION:\(esc(n))") }
    ics += "END:VEVENT\r\n"
}
ics += "END:VCALENDAR\r\n"
do {
    try ics.write(toFile: out, atomically: true, encoding: .utf8)
} catch {
    FileHandle.standardError.write("Could not write \(out): \(error)\n".data(using: .utf8)!)
    exit(1)
}
print("\(seen.count) events from \(chosen.count) calendars -> \(out)")
