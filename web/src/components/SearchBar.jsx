import React, { useEffect, useRef, useState } from "react";
import { Camera, Mic, Search, X } from "lucide-react";
import { fetchSuggestions } from "../api/webscoutApi.js";

export function SearchBar({
  value,
  onChange,
  onSubmit,
  collection,
  variant = "hero",
  onVisualClick,
  onVoiceUnsupported,
}) {
  const [suggestions, setSuggestions] = useState([]);
  const [open, setOpen] = useState(false);
  const [activeIndex, setActiveIndex] = useState(-1);
  const [listening, setListening] = useState(false);
  const containerRef = useRef(null);
  const inputRef = useRef(null);

  useEffect(() => {
    const handleOutside = (e) => {
      if (containerRef.current && !containerRef.current.contains(e.target)) {
        setOpen(false);
      }
    };
    document.addEventListener("mousedown", handleOutside);
    return () => document.removeEventListener("mousedown", handleOutside);
  }, []);

  useEffect(() => {
    let cancelled = false;
    const trimmed = value.trim();
    if (!open || !trimmed) {
      if (!trimmed) setSuggestions([]);
      return undefined;
    }

    const timer = setTimeout(async () => {
      try {
        const res = await fetchSuggestions({ q: trimmed, collection, limit: 6 });
        if (!cancelled) {
          setSuggestions(res.suggestions || []);
          setActiveIndex(-1);
        }
      } catch {
        if (!cancelled) setSuggestions([]);
      }
    }, 110);

    return () => {
      cancelled = true;
      clearTimeout(timer);
    };
  }, [value, collection, open]);

  const handleVoice = () => {
    const SpeechRec = window.SpeechRecognition || window.webkitSpeechRecognition;
    if (!SpeechRec) {
      onVoiceUnsupported?.();
      return;
    }
    const recognition = new SpeechRec();
    recognition.lang = "en-US";
    recognition.interimResults = false;
    setListening(true);
    recognition.onresult = (event) => {
      const spoken = event.results?.[0]?.[0]?.transcript || "";
      if (spoken) {
        onChange(spoken);
        onSubmit(spoken);
      }
    };
    recognition.onerror = () => setListening(false);
    recognition.onend = () => setListening(false);
    recognition.start();
  };

  const handleKeyDown = (e) => {
    if (!open || suggestions.length === 0) {
      if (e.key === "Enter") {
        e.preventDefault();
        setOpen(false);
        onSubmit(value);
      }
      return;
    }

    if (e.key === "ArrowDown") {
      e.preventDefault();
      setActiveIndex((prev) => (prev + 1) % suggestions.length);
    } else if (e.key === "ArrowUp") {
      e.preventDefault();
      setActiveIndex((prev) => (prev <= 0 ? suggestions.length - 1 : prev - 1));
    } else if (e.key === "Escape") {
      setOpen(false);
    } else if (e.key === "Enter") {
      e.preventDefault();
      const chosen = activeIndex >= 0 ? suggestions[activeIndex].term : value;
      onChange(chosen);
      setOpen(false);
      onSubmit(chosen);
    }
  };

  const isHero = variant === "hero";

  return (
    <div
      ref={containerRef}
      className={`relative w-full ${isHero ? "max-w-[660px]" : "max-w-[700px]"}`}
    >
      <div
        className={`flex items-center rounded-full bg-white dark:bg-slate-900 border transition-all ${
          isHero
            ? "h-[54px] pl-5 pr-1.5 border-slate-200/90 dark:border-slate-700 shadow-[0_8px_30px_rgba(15,23,42,0.07)] hover:shadow-[0_10px_34px_rgba(37,99,235,0.12)] focus-within:border-blue-400"
            : "h-[46px] pl-4 pr-1.5 border-slate-200 dark:border-slate-700 shadow-[0_2px_10px_rgba(15,23,42,0.06)] focus-within:border-blue-500"
        }`}
      >
        {isHero && <Search className="w-[18px] h-[18px] text-slate-400 mr-3 shrink-0" />}

        <input
          ref={inputRef}
          type="text"
          value={value}
          onFocus={() => setOpen(true)}
          onChange={(e) => {
            onChange(e.target.value);
            setOpen(true);
          }}
          onKeyDown={handleKeyDown}
          placeholder="Search anything..."
          aria-label="Search WebScout"
          className="flex-1 bg-transparent text-[15px] text-slate-800 dark:text-slate-100 placeholder:text-slate-400 focus:outline-none min-w-0"
        />

        {value && (
          <button
            type="button"
            onClick={() => {
              onChange("");
              inputRef.current?.focus();
            }}
            title="Clear query"
            className="p-1.5 text-slate-400 hover:text-slate-600 dark:hover:text-slate-200 transition-colors"
          >
            <X className="w-4 h-4" />
          </button>
        )}

        <div className="h-5 w-px bg-slate-200 dark:bg-slate-700 mx-1.5 hidden sm:block" />

        <button
          type="button"
          onClick={handleVoice}
          title={listening ? "Listening..." : "Voice search"}
          className={`p-2 rounded-full transition-colors ${
            listening
              ? "text-blue-600 bg-blue-50 dark:bg-blue-950"
              : "text-slate-500 hover:text-blue-600 hover:bg-slate-100 dark:hover:bg-slate-800"
          }`}
        >
          <Mic className="w-[17px] h-[17px]" />
        </button>

        <button
          type="button"
          onClick={onVisualClick}
          title="Filter by crawled site or image matches"
          className="p-2 mr-1 rounded-full text-slate-500 hover:text-blue-600 hover:bg-slate-100 dark:hover:bg-slate-800 transition-colors"
        >
          <Camera className="w-[17px] h-[17px]" />
        </button>

        <button
          type="button"
          onClick={() => {
            setOpen(false);
            onSubmit(value);
          }}
          aria-label="Run search"
          className={`flex items-center justify-center rounded-full bg-[#0B57D0] hover:bg-[#0842A0] active:scale-[0.98] text-white transition-all shrink-0 ${
            isHero ? "w-[62px] h-[42px]" : "w-[54px] h-[36px]"
          }`}
        >
          <Search className="w-[18px] h-[18px]" />
        </button>
      </div>

      {open && suggestions.length > 0 && (
        <div className="absolute left-0 right-0 mt-2 rounded-2xl bg-white dark:bg-slate-900 border border-slate-200 dark:border-slate-700 shadow-xl overflow-hidden z-40 py-1.5">
          {suggestions.map((item, idx) => (
            <button
              key={item.term}
              type="button"
              onMouseDown={(e) => {
                e.preventDefault();
                onChange(item.term);
                setOpen(false);
                onSubmit(item.term);
              }}
              className={`w-full px-4 py-2 flex items-center justify-between text-left text-[14px] transition-colors ${
                idx === activeIndex
                  ? "bg-blue-50 dark:bg-slate-800 text-blue-700 dark:text-blue-300"
                  : "text-slate-700 dark:text-slate-200 hover:bg-slate-50 dark:hover:bg-slate-800/70"
              }`}
            >
              <span className="flex items-center gap-3">
                <Search className="w-3.5 h-3.5 text-slate-400" />
                <span>{item.term}</span>
              </span>
              <span className="text-[11px] font-mono text-slate-400">
                {item.docFreq != null
                  ? `${item.docFreq} ${item.docFreq === 1 ? "doc" : "docs"}`
                  : "web"}
              </span>
            </button>
          ))}
        </div>
      )}
    </div>
  );
}
