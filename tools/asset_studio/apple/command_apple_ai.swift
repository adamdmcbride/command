// command-apple-ai: the Mac's own built-in models for the Command Asset Studio (no downloads).
//
//   command-apple-ai status                         JSON: which built-in models this Mac has ready
//   command-apple-ai ask --prompt TEXT [--image PNG ...] [--max-tokens N] [--shape studio-chat --choices JSON]
//                                                   the on-device language model (Apple Intelligence,
//                                                   FoundationModels); pictures need macOS 27; a shape
//                                                   makes the answer that JSON (guided generation)
//   command-apple-ai image --prompt TEXT --out PNG [--style animation|illustration|sketch] [--count N]
//                                                   Image Playground's on-device image model
//   command-apple-ai cutout --in PNG --out PNG      Vision's subject lifting: the background made clear
//   command-apple-ai classify --in WAV [--top N]    SoundAnalysis' built-in sound classifier (300+
//                                                   kinds): JSON of the likeliest kinds over the whole sound
//   command-apple-ai score --in PNG [--in PNG ...]  Vision's aesthetics scores (-1..1; "utility" for
//                                                   screenshots and documents): JSON, best first
//   command-apple-ai similar --a PNG --b PNG [--b PNG ...]
//                                                   Vision feature prints: JSON distance of each b to a
//                                                   (0 the same picture; about 0.4-0.6 same kind of thing)
//   command-apple-ai transcribe --in WAV [--locale en-US]
//                                                   Speech's on-device transcriber (SpeechAnalyzer): the words
// Apple's cloud model (Private Cloud Compute) is reached through Apple's own `fm` tool
// (`fm respond --model pcc`; studiod/agents.py): a program of ours would need an entitlement Apple
// grants on request (the request fails with ModelManagerError 1046 without it).
// Image Playground's ImageCreator is deprecated in macOS 27 and answers "notSupported" to programs
// (only its interactive sheet makes pictures), so `image` stays for Macs where it still works.
//
// Build: swiftc -O -parse-as-library tools/asset_studio/apple/command_apple_ai.swift -o <bin>
// (tools/asset_studio/install-ai-lanes.sh --only apple). Errors go to stderr with exit 1; a model
// this Mac cannot run exits 3 ("not available: <reason>").
import AVFoundation
import CoreImage
import CoreImage.CIFilterBuiltins
import Foundation
import FoundationModels
import ImageIO
import ImagePlayground
import SoundAnalysis
import Speech
import UniformTypeIdentifiers
import Vision

struct Failure: Error, CustomStringConvertible {
    let description: String
    let code: Int32
    init(_ description: String, code: Int32 = 1) { self.description = description; self.code = code }
}

func option(_ args: [String], _ name: String) -> String? {
    guard let at = args.firstIndex(of: "--" + name), at + 1 < args.count else { return nil }
    return args[at + 1]
}

func options(_ args: [String], _ name: String) -> [String] {
    var found: [String] = []
    var index = 0
    while index < args.count - 1 {
        if args[index] == "--" + name { found.append(args[index + 1]); index += 2 } else { index += 1 }
    }
    return found
}

func loadImage(_ path: String) throws -> CGImage {
    guard let source = CGImageSourceCreateWithURL(URL(fileURLWithPath: path) as CFURL, nil),
          let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else { throw Failure("cannot read \(path)") }
    return image
}

func savePNG(_ image: CGImage, _ path: String) throws {
    let url = URL(fileURLWithPath: path)
    guard let target = CGImageDestinationCreateWithURL(url as CFURL, UTType.png.identifier as CFString, 1, nil) else {
        throw Failure("cannot write \(path)")
    }
    CGImageDestinationAddImage(target, image, nil)
    if !CGImageDestinationFinalize(target) { throw Failure("cannot write \(path)") }
}

func json(_ value: [String: Any]) -> String {
    let data = try! JSONSerialization.data(withJSONObject: value, options: [.sortedKeys])
    return String(data: data, encoding: .utf8)!
}

func languageModelState() -> (Bool, String) {
    switch SystemLanguageModel.default.availability {
    case .available: return (true, "available")
    case .unavailable(let reason):
        switch reason {
        case .deviceNotEligible: return (false, "this Mac cannot run Apple Intelligence")
        case .appleIntelligenceNotEnabled: return (false, "Apple Intelligence is off (System Settings > Apple Intelligence & Siri)")
        case .modelNotReady: return (false, "the model is still downloading")
        @unknown default: return (false, "unavailable (\(reason))")
        }
    @unknown default: return (false, "unknown")
    }
}

func status() async {
    let (talks, why) = languageModelState()
    var images = false
    var imageWhy = "unavailable"
    var styles: [String] = []
    do {
        let creator = try await ImageCreator()
        images = true
        imageWhy = "available"
        styles = creator.availableStyles.map { styleName($0) }
    } catch {
        imageWhy = "\(error)"
    }
    print(json(["language_model": talks, "language_model_reason": why, "image_model": images,
                "image_model_reason": imageWhy, "image_styles": styles, "cutout": true,
                "macos": ProcessInfo.processInfo.operatingSystemVersionString]))
}

func styleName(_ style: ImagePlaygroundStyle) -> String {
    if style == .animation { return "animation" }
    if style == .illustration { return "illustration" }
    if style == .sketch { return "sketch" }
    return "\(style)"
}

/// The Studio AI's answer (studiod/unit_chat.py): {"reply", "actions": [{"do", ...}]}. Guided
/// generation keeps the small on-device model to this shape, which it cannot keep from words alone:
/// each kind of change is its own object, and its names can only be ones the studio offers now
/// (choices: {"schemes", "finishes", "looks", "lights", "views", "regions", "parts"}).
func studioChatSchema(_ choicesJSON: String?) throws -> GenerationSchema {
    var choices: [String: [String]] = [:]
    if let data = choicesJSON?.data(using: .utf8),
       let read = try? JSONSerialization.jsonObject(with: data) as? [String: Any] {
        for (key, value) in read {
            choices[key] = (value as? [Any] ?? []).map { "\($0)" }
        }
    }
    let text = DynamicGenerationSchema(type: String.self)
    func one(_ name: String, _ values: [String]) -> DynamicGenerationSchema {
        DynamicGenerationSchema(name: name, anyOf: values)
    }
    func kind(_ name: String, _ about: String, _ fields: [(String, DynamicGenerationSchema)]) -> DynamicGenerationSchema {
        var properties = [DynamicGenerationSchema.Property(name: "do", schema: one(name + "Do", [name]))]
        for (field, schema) in fields {
            properties.append(DynamicGenerationSchema.Property(name: field, schema: schema))
        }
        return DynamicGenerationSchema(name: name, description: about, properties: properties)
    }
    var kinds: [DynamicGenerationSchema] = []
    func named(_ name: String, _ key: String, _ about: String) {
        if let values = choices[key], !values.isEmpty {
            kinds.append(kind(name, about, [("name", one(name + "Name", values))]))
        }
    }
    named("scheme", "schemes", "ready-made colours on the largest regions")
    named("finish", "finishes", "the surface: matte, gloss, metal ...")
    named("look", "looks", "Toon, Studio-made or Original")
    named("light", "lights", "the showroom's light: studio, day, dusk, night ...")
    named("view", "views", "the camera: showroom, battlefield, close-up ...")
    if let regions = choices["regions"], !regions.isEmpty {
        kinds.append(kind("colour", "paint one region", [("region", one("colourRegion", regions)), ("colour", text)]))
        kinds.append(kind("team_region", "whether a region wears the player's colour",
                          [("region", one("teamRegion", regions)), ("on", DynamicGenerationSchema(type: Bool.self))]))
    }
    if let parts = choices["parts"], !parts.isEmpty {
        kinds.append(kind("part_size", "make a part bigger (up to 1.3) or smaller (down to 0.7)",
                          [("part", one("sizePart", parts)),
                           ("size", DynamicGenerationSchema(type: Double.self, guides: [.range(0.7...1.3)]))]))
    }
    kinds.append(kind("wear", "0 clean to 1 battle-worn", [("amount", DynamicGenerationSchema(type: Double.self, guides: [.range(0.0...1.0)]))]))
    kinds.append(kind("team_colour", "the player's colour, #rrggbb", [("colour", text)]))
    kinds.append(kind("make_toon", "build a Toon version", []))
    kinds.append(kind("open_unit", "show another unit", [("name", text)]))
    kinds.append(kind("new_unit", "start making a brand-new unit", [("idea", text)]))
    kinds.append(kind("reset", "back to the unit's own paint or parts", [("what", one("resetWhat", ["paint", "parts"]))]))
    let action = DynamicGenerationSchema(name: "Action", description: "one change to the unit", anyOf: kinds)
    let answer = DynamicGenerationSchema(name: "Answer", properties: [
        DynamicGenerationSchema.Property(name: "reply", description: "what you changed, in one or two short friendly sentences", schema: text),
        DynamicGenerationSchema.Property(name: "actions", description: "only the changes the owner asked for, in order; none when unclear",
                                         schema: DynamicGenerationSchema(arrayOf: action, minimumElements: 0, maximumElements: 12)),
    ])
    return try GenerationSchema(root: answer, dependencies: [])
}

func ask(_ args: [String]) async throws {
    guard let prompt = option(args, "prompt") else { throw Failure("ask: --prompt TEXT") }
    let (talks, why) = languageModelState()
    if !talks { throw Failure("not available: \(why)", code: 3) }
    // (game pictures of tanks and guns can trip the default guardrails; a refusal prints "unclear")
    let session = LanguageModelSession(model: SystemLanguageModel(guardrails: .permissiveContentTransformations))
    let generation = GenerationOptions(temperature: 0.0, maximumResponseTokens: Int(option(args, "max-tokens") ?? "200"))
    let pictures = options(args, "image")
    var answer = "unclear"
    do {
    if option(args, "shape") == "studio-chat" {
        let schema = try studioChatSchema(option(args, "choices"))
        if pictures.isEmpty {
            answer = try await session.respond(to: prompt, schema: schema, options: generation).content.jsonString
        } else {
            let first = Attachment(try loadImage(pictures[0]))
            let full = Prompt {
                first
                prompt
            }
            answer = try await session.respond(to: full, schema: schema, options: generation).content.jsonString
        }
    } else if pictures.isEmpty {
        answer = try await session.respond(to: prompt, options: generation).content
    } else {
        // (one or two pictures: the picked concept and the model's picture, as the judge asks)
        let first = Attachment(try loadImage(pictures[0]))
        let full: Prompt
        if pictures.count > 1 {
            let second = Attachment(try loadImage(pictures[1]))
            full = Prompt {
                first
                second
                prompt
            }
        } else {
            full = Prompt {
                first
                prompt
            }
        }
        answer = try await session.respond(to: full, options: generation).content
    }
    } catch {
        FileHandle.standardError.write("the model declined: \(error)\n".data(using: .utf8)!)
    }
    print(answer)
}

func image(_ args: [String]) async throws {
    guard let prompt = option(args, "prompt"), let out = option(args, "out") else {
        throw Failure("image: --prompt TEXT --out PNG")
    }
    let wanted = option(args, "style") ?? "animation"
    let count = max(1, Int(option(args, "count") ?? "1") ?? 1)
    let creator: ImageCreator
    do { creator = try await ImageCreator() } catch { throw Failure("not available: \(error)", code: 3) }
    guard let style = creator.availableStyles.first(where: { styleName($0) == wanted }) else {
        throw Failure("not available: style \(wanted) (this Mac has \(creator.availableStyles.map { styleName($0) }))", code: 3)
    }
    var made = 0
    for try await picture in creator.images(for: [.text(prompt)], style: style, limit: count) {
        let path = count == 1 ? out : out.replacingOccurrences(of: ".png", with: "_\(made).png")
        try savePNG(picture.cgImage, path)
        print("wrote \(path)")
        made += 1
        print("\(Int(100 * Double(made) / Double(count)))%")
    }
    if made == 0 { throw Failure("the image model made nothing") }
}

func cutout(_ args: [String]) throws {
    guard let input = option(args, "in"), let out = option(args, "out") else { throw Failure("cutout: --in PNG --out PNG") }
    let picture = try loadImage(input)
    let request = VNGenerateForegroundInstanceMaskRequest()
    let handler = VNImageRequestHandler(cgImage: picture, options: [:])
    try handler.perform([request])
    guard let result = request.results?.first, !result.allInstances.isEmpty else { throw Failure("no subject found in \(input)") }
    let mask = try result.generateScaledMaskForImage(forInstances: result.allInstances, from: handler)
    let filter = CIFilter.blendWithMask()
    filter.inputImage = CIImage(cgImage: picture)
    filter.backgroundImage = CIImage(color: .clear).cropped(to: CGRect(x: 0, y: 0, width: picture.width, height: picture.height))
    filter.maskImage = CIImage(cvPixelBuffer: mask)
    let context = CIContext()
    guard let blended = filter.outputImage,
          let made = context.createCGImage(blended, from: blended.extent, format: .RGBA8, colorSpace: CGColorSpace(name: CGColorSpace.sRGB)) else {
        throw Failure("cutout failed")
    }
    try savePNG(made, out)
    print("wrote \(out) (\(result.allInstances.count) subject(s))")
}

final class Heard: NSObject, SNResultsObserving {
    var totals: [String: Double] = [:]
    var windows = 0
    var failure: Error?
    func request(_ request: SNRequest, didProduce result: SNResult) {
        guard let result = result as? SNClassificationResult else { return }
        windows += 1
        for item in result.classifications { totals[item.identifier, default: 0] += item.confidence }
    }
    func request(_ request: SNRequest, didFailWithError error: Error) { failure = error }
}

func classify(_ args: [String]) throws {
    guard let input = option(args, "in") else { throw Failure("classify: --in WAV") }
    let top = Int(option(args, "top") ?? "5") ?? 5
    let analyzer = try SNAudioFileAnalyzer(url: URL(fileURLWithPath: input))
    let request = try SNClassifySoundRequest(classifierIdentifier: .version1)
    // short sounds (a shot is under a second) need the smallest window the classifier allows
    switch request.windowDurationConstraint {
    case .enumeratedDurations(let durations): if let least = durations.min(by: { $0.seconds < $1.seconds }) { request.windowDuration = least }
    case .durationRange(let range): request.windowDuration = range.start
    @unknown default: break
    }
    request.overlapFactor = 0.5
    let heard = Heard()
    try analyzer.add(request, withObserver: heard)
    analyzer.analyze()
    if let failure = heard.failure { throw Failure("classify: \(failure)") }
    let windows = max(heard.windows, 1)
    let best = heard.totals.sorted { $0.value > $1.value }.prefix(top)
    print(json(["windows": heard.windows, "kinds": best.map { ["kind": $0.key, "confidence": (($0.value / Double(windows)) * 1000).rounded() / 1000] }]))
}

func score(_ args: [String]) async throws {
    let inputs = options(args, "in")
    if inputs.isEmpty { throw Failure("score: --in PNG [--in PNG ...]") }
    var rows: [[String: Any]] = []
    for path in inputs {
        let result = try await CalculateImageAestheticsScoresRequest().perform(on: try loadImage(path))
        rows.append(["path": path, "overall": (Double(result.overallScore) * 1000).rounded() / 1000, "utility": result.isUtility])
    }
    rows.sort { ($0["overall"] as! Double) > ($1["overall"] as! Double) }
    print(json(["scores": rows]))
}

func similar(_ args: [String]) async throws {
    guard let a = option(args, "a") else { throw Failure("similar: --a PNG --b PNG [--b PNG ...]") }
    let others = options(args, "b")
    if others.isEmpty { throw Failure("similar: --a PNG --b PNG [--b PNG ...]") }
    let request = GenerateImageFeaturePrintRequest()
    let base = try await request.perform(on: try loadImage(a))
    var rows: [[String: Any]] = []
    for path in others {
        let print_ = try await request.perform(on: try loadImage(path))
        rows.append(["path": path, "distance": (try base.distance(to: print_) * 1000).rounded() / 1000])
    }
    print(json(["a": a, "distances": rows]))
}

func transcribe(_ args: [String]) async throws {
    guard let input = option(args, "in") else { throw Failure("transcribe: --in WAV [--locale en-US]") }
    let locale = Locale(identifier: option(args, "locale") ?? "en-US")
    guard SpeechTranscriber.isAvailable else { throw Failure("not available: SpeechTranscriber", code: 3) }
    let transcriber = SpeechTranscriber(locale: locale, preset: .transcription)
    // the language's model is a system download, made on first use
    if let install = try await AssetInventory.assetInstallationRequest(supporting: [transcriber]) {
        try await install.downloadAndInstall()
    }
    let file = try AVAudioFile(forReading: URL(fileURLWithPath: input))
    let analyzer = SpeechAnalyzer(modules: [transcriber])
    let collect = Task { () -> String in
        var text = ""
        for try await result in transcriber.results where result.isFinal { text += String(result.text.characters) }
        return text
    }
    if let end = try await analyzer.analyzeSequence(from: file) {
        try await analyzer.finalizeAndFinish(through: end)
    } else {
        await analyzer.cancelAndFinishNow()
    }
    let text = try await collect.value.trimmingCharacters(in: .whitespacesAndNewlines)
    print(json(["locale": locale.identifier, "text": text]))
}

@main
struct CommandAppleAI {
    static func main() async {
        let args = Array(CommandLine.arguments.dropFirst())
        do {
            switch args.first ?? "" {
            case "status": await status()
            case "ask": try await ask(Array(args.dropFirst()))
            case "image": try await image(Array(args.dropFirst()))
            case "cutout": try cutout(Array(args.dropFirst()))
            case "classify": try classify(Array(args.dropFirst()))
            case "score": try await score(Array(args.dropFirst()))
            case "similar": try await similar(Array(args.dropFirst()))
            case "transcribe": try await transcribe(Array(args.dropFirst()))
            default:
                FileHandle.standardError.write("usage: command-apple-ai status | ask | image | cutout | classify | score | similar | transcribe\n".data(using: .utf8)!)
                exit(2)
            }
        } catch let failure as Failure {
            FileHandle.standardError.write("\(failure.description)\n".data(using: .utf8)!)
            exit(failure.code)
        } catch {
            FileHandle.standardError.write("\(error)\n".data(using: .utf8)!)
            exit(1)
        }
    }
}
