import React from "react";

export function WebScoutEmblem({ className = "w-8 h-8" }) {
  return (
    <svg
      viewBox="0 0 64 64"
      fill="none"
      xmlns="http://www.w3.org/2000/svg"
      className={className}
      aria-hidden="true"
    >
      <defs>
        <linearGradient id="wsRing" x1="8" y1="56" x2="56" y2="8" gradientUnits="userSpaceOnUse">
          <stop offset="0%" stopColor="#1D4ED8" />
          <stop offset="60%" stopColor="#2563EB" />
          <stop offset="100%" stopColor="#6366F1" />
        </linearGradient>
        <linearGradient id="wsArrow" x1="20" y1="44" x2="46" y2="18" gradientUnits="userSpaceOnUse">
          <stop offset="0%" stopColor="#2563EB" />
          <stop offset="100%" stopColor="#7C3AED" />
        </linearGradient>
      </defs>
      <path
        d="M44.5 14.2A21.5 21.5 0 1 0 52.8 34"
        stroke="url(#wsRing)"
        strokeWidth="5.2"
        strokeLinecap="round"
      />
      <path
        d="M22 33.5L43 21L32.5 42.5L29.5 34.5L22 33.5Z"
        fill="url(#wsArrow)"
      />
      <path
        d="M50 7L51.9 12.1L57 14L51.9 15.9L50 21L48.1 15.9L43 14L48.1 12.1L50 7Z"
        fill="#2563EB"
      />
    </svg>
  );
}

export function WebScoutWordmark({ size = "md" }) {
  const textClass = size === "lg" ? "text-[42px] sm:text-[48px]" : "text-[20px]";
  return (
    <span className={`font-bold tracking-tight select-none leading-none ${textClass}`}>
      <span className="text-slate-900 dark:text-white">Web</span>
      <span className="bg-gradient-to-r from-blue-600 to-indigo-600 bg-clip-text text-transparent">
        Scout
      </span>
    </span>
  );
}
