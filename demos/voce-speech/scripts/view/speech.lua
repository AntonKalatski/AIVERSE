-- VOCE web demo: pick a line and a voice, hear it, watch the mouth follow the phonemes (sound.speaking viseme
-- weights) and the karaoke caption (sound.caption). "neural" / "neural_male" play lines baked with Kokoro neural
-- voices through VOCE's on-device path (aiverse_speech_say, audio/speech_providers.json; the engine places lips and
-- words on the recording), the other voices are VOCE's formant synthesizer running on the device. docs/speech.md
local LINES = {
  {short = "Стой!", text = "Стой! Кто идёт?", lang = "ru"},
  {short = "Путник", text = "Здравствуй, путник. Дорога на север закрыта до утра.", lang = "ru"},
  {short = "Hello", text = "Hello, traveller. The north road is closed until morning.", lang = "en"},
  {short = "Замок", text = "Я нашёл *древний* з+амок. [pause 300] Идём, пока светло.", lang = "ru"},
  {short = "Числа", text = "До цели 1250 метров, осталось 3 минуты.", lang = "ru"},
  {short = "Mission", text = "Mission complete. Returning to base in 15 seconds.", lang = "en"},
  {short = "Вопрос?", text = "Ты правда думаешь, что он вернётся?", lang = "ru"},
}
local VOICES = {"neural", "neural_male", "narrator", "guard", "heroine", "child", "elder", "giant", "robot", "ghost", "crowd"}
local SPEAKER = 1
local line, voice, seed, speed = 2, "neural", 1, 1.0
local handle = nil

local function plain(s) return (s:gsub("%[pause %d+%]", ""):gsub("[%+%*]", "")) end
local function short(t) local out = {} for i, l in ipairs(t) do out[i] = {short = l.short} end return out end

local function publish()
  ui.set("lines", short(LINES))
  ui.set("voices", VOICES)
  ui.set("line", line)
  ui.set("voice", voice)
  ui.set("seed", seed)
  ui.set("speed", string.format("%.2f", speed))
  ui.set("text", LINES[line].text)
end

-- "neural" / "neural_male": the baked Kokoro voice of the line's language.
local function voiceFor(i)
  local suffix = voice == "neural_male" and "_m" or (voice == "neural" and "" or nil)
  if not suffix then return voice end
  return (LINES[i].lang == "en" and "neural_en" or "neural_ru") .. suffix
end

local function say(i, interrupt)
  return sound.say(LINES[i].text, {voice = voiceFor(i), seed = seed, pitch = speed, speaker = SPEAKER, label = voice,
                                   interrupt = interrupt ~= false})
end

ui.set("mouthW", "70dp"); ui.set("mouthH", "8dp"); ui.set("mouthTop", "40dp")
ui.set("captionOn", false); ui.set("before", ""); ui.set("word", ""); ui.set("after", "")
ui.set("status", "Press Speak (browsers start audio after the first click).")
publish()
ui.open("speech")

ui.on("line", function(a) line = a[1]; publish(); say(line) end)
ui.on("voice", function(a) voice = a[1]; publish(); say(line) end)
ui.on("seed", function(a) seed = math.max(1, seed + a[1]); publish() end)
ui.on("speed", function(a) speed = math.min(1.5, math.max(0.7, speed + 0.1 * a[1])); publish() end)
ui.on("say", function() say(line) end)
ui.on("stop", function() sound.silence(SPEAKER) end)
ui.on("queue", function()
  say(line)
  for k = 1, 2 do say((line + k - 1) % #LINES + 1, false) end
end)

view.on_frame(function()
  local h, queued = sound.speaker(SPEAKER)
  local w = 0.0
  if h then
    local playing, time, word, wordText, vis = sound.speaking(h)
    if playing and vis then
      local open = 4 + 46 * vis.aa + 16 * vis.ee + 34 * vis.oh + 6 * vis.fv
      local wide = 70 + 50 * vis.ee - 26 * vis.oh - 10 * vis.mbp
      ui.set("mouthH", string.format("%ddp", math.floor(open + 0.5)))
      ui.set("mouthW", string.format("%ddp", math.floor(wide + 0.5)))
      ui.set("mouthTop", string.format("%ddp", math.floor(44 - open / 2 + 0.5)))
      local before, cur, after = sound.caption(h)
      ui.set("captionOn", before ~= nil)
      if before then ui.set("before", plain(before)); ui.set("word", plain(cur)); ui.set("after", plain(after)) end
      ui.set("status", string.format("%s  %.2f s  word %s  aa %.2f ee %.2f oh %.2f fv %.2f mbp %.2f  queued %d",
        voice, time, word or "-", vis.aa, vis.ee, vis.oh, vis.fv, vis.mbp, queued or 0))
      return
    end
  end
  ui.set("mouthH", "8dp"); ui.set("mouthW", "70dp"); ui.set("mouthTop", "40dp")
  ui.set("captionOn", false)
end)
