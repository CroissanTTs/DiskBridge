export function Mark() {
  return (
    <svg viewBox="0 0 44 44" width="40" height="40" fill="none" aria-hidden>
      <defs>
        <linearGradient id="brand" x1="0" y1="0" x2=".7" y2="1">
          <stop stopColor="#559aff" />
          <stop offset="1" stopColor="#204ddd" />
        </linearGradient>
      </defs>
      <rect width="44" height="44" rx="12" fill="url(#brand)" />
      <g strokeLinecap="round" strokeWidth="4.5">
        <path stroke="white" d="M8.8 25v-3a13.2 12 0 0 1 26.4 0v3" />
        <path stroke="#7df7e3" d="M17.5 23a4.5 4.5 0 0 1 9 0" />
        <path stroke="white" d="M8 32h9" />
        <path stroke="#7df7e3" d="M27 32h9" />
      </g>
    </svg>
  )
}

export function DrivesArt() {
  // The two cases, bevels, cable and cast shadows are scalable vector drawings.
  return (
    <svg className="drives-art" viewBox="0 0 470 252" fill="none" aria-hidden="true">
      <defs>
        <linearGradient id="darkside" x2="1" y2=".1">
          <stop stopColor="#273d5c" />
          <stop offset=".05" stopColor="#435c80" />
          <stop offset=".34" stopColor="#233553" />
          <stop offset=".465" stopColor="#395170" />
          <stop offset=".49" stopColor="#182b48" />
          <stop offset="1" stopColor="#263b58" />
        </linearGradient>
        <linearGradient id="dark" x1="0" y1="0" x2=".88" y2=".75">
          <stop stopColor="#6e89ae" />
          <stop offset=".36" stopColor="#466284" />
          <stop offset=".8" stopColor="#263d60" />
          <stop offset="1" stopColor="#263c58" />
        </linearGradient>
        <linearGradient id="silver" x1="0" y1=".1" x2="1" y2=".75">
          <stop stopColor="#fbfdff" />
          <stop offset=".36" stopColor="#e7effc" />
          <stop offset=".6" stopColor="#f6faff" />
          <stop offset="1" stopColor="#c5d6ef" />
        </linearGradient>
        <linearGradient id="edge" x1="0" y1=".25" x2="1" y2=".3">
          <stop stopColor="#96afcf" />
          <stop offset=".03" stopColor="#ccd9eb" />
          <stop offset=".32" stopColor="#aec3df" />
          <stop offset=".44" stopColor="#e3ebf7" />
          <stop offset=".5" stopColor="#8fa8c7" />
          <stop offset="1" stopColor="#778fac" />
        </linearGradient>
        <linearGradient id="cord" x1="0" y1="1" x2="1" y2="0">
          <stop stopColor="#1e6def" />
          <stop offset=".6" stopColor="#2686ed" />
          <stop offset="1" stopColor="#1ac7b6" />
        </linearGradient>
        <linearGradient id="plug" x1="0" y1="0" x2=".3" y2="1">
          <stop stopColor="#e8f1ff" />
          <stop offset=".6" stopColor="#bdd0ed" />
          <stop offset=".61" stopColor="#8ba4c6" />
          <stop offset="1" stopColor="#a9bede" />
        </linearGradient>
        <filter id="blur" x="-60%" y="-90%" width="250%" height="300%">
          <feGaussianBlur stdDeviation="10" />
        </filter>
        <filter id="blur2" x="-60%" y="-90%" width="250%" height="300%">
          <feGaussianBlur stdDeviation="3" />
        </filter>
        <path id="case" d="M2 53Q-6 48 3 43L100 1Q112 -4 124 2L197 39Q208 45 197 50L99 94Q87 99 75 93Z" />
        <path id="wall" d="M-2 48L202 45V62Q202 66 196 69L99 113Q87 118 75 112L3 73Q-2 70 -2 66Z" />
        <path id="wire" d="M72 156C7 183 97 228 153 198L296 130C369 94 468 132 404 168L373 184" />
        <path
          id="etch"
          d="M0 4v-2c0 -9 24 -9 24 0v2M8 2c0 -3 8 -3 8 0M0 9h8m8 0h8"
          strokeWidth="2.5"
          strokeLinecap="round"
        />
      </defs>
      <g opacity=".42" stroke="#bfd2ea" strokeWidth=".8" strokeDasharray="3 5">
        <path d="M14 116L255 9m-65 236L465 121M40 180l206-93m35-56 192 102M66 113L304 238M138 21L421 170" />
      </g>
      <g fill="#588de8">
        <circle cx="82" cy="82" r="3" opacity=".38" />
        <circle cx="404" cy="64" r="2.8" opacity=".75" />
        <circle cx="53" cy="117" r="2.3" opacity=".65" />
      </g>
      <g stroke="#4d92ed" strokeWidth="1.8" strokeLinecap="round" opacity=".6">
        <path d="M143 25v10m-5-5h10m139 177v10m-5-5h10" />
      </g>
      <path d="M343 38v11m-5.5-5.5h11" stroke="#37c4b2" strokeWidth="2" strokeLinecap="round" />
      <g strokeLinecap="round">
        <use
          href="#wire"
          transform="translate(2 7)"
          stroke="#2462b6"
          strokeOpacity=".34"
          strokeWidth="7"
          filter="url(#blur2)"
        />
        <use href="#wire" stroke="url(#cord)" strokeWidth="7" />
        <use href="#wire" transform="translate(0 -1.4)" stroke="white" strokeOpacity=".6" strokeWidth="1.3" />
      </g>
      <g transform="translate(72 40)">
        <use href="#case" transform="translate(5 35)" fill="#355692" opacity=".28" filter="url(#blur)" />
        <use href="#case" transform="translate(1 24)" fill="#335181" opacity=".3" filter="url(#blur2)" />
        <use href="#wall" fill="url(#darkside)" />
        <use href="#case" transform="translate(0 3)" fill="#182c48" />
        <use href="#case" fill="url(#dark)" stroke="#728eb3" strokeWidth=".9" />
        <use href="#case" transform="translate(2.9 1.6) scale(.971)" stroke="white" strokeOpacity=".24" />
        <g transform="matrix(1.11 -.5 1 .55 86 52)">
          <use href="#etch" stroke="#c4dbf7" opacity=".86" />
        </g>
        <g transform="matrix(1 .54 0 1 14 63)">
          <rect width="19" height="4" rx="2" fill="#112341" />
          <rect x="1" width="17" height="2.5" rx="1.2" fill="#51eddc" />
          <rect x="45" y="-1.5" width="13" height="5.6" rx="2.5" fill="#12243e" />
        </g>
        <g transform="matrix(1 -.45 0 1 120 94)" fill="#101f39" opacity=".8">
          {Array.from({ length: 12 }, (_, i) => (
            <rect key={i} x={i * 4.5} y="-3" width="2" height="7" rx="1" />
          ))}
        </g>
      </g>
      <g transform="translate(73 151) rotate(-24)">
        <rect x="-10" y="-3" width="26" height="10" rx="3" fill="#254672" />
        <rect x="-4" y="-4.4" width="24" height="10" rx="3" fill="url(#plug)" />
        <rect x="18" y="-2.5" width="9" height="6.7" fill="#748da9" />
        <path d="M21 -1h4m-4 3h4" stroke="#354c69" />
      </g>
      <g transform="translate(216 88)">
        <use href="#case" transform="translate(5 35)" fill="#3661a0" opacity=".24" filter="url(#blur)" />
        <use href="#case" transform="translate(1 24)" fill="#577096" opacity=".28" filter="url(#blur2)" />
        <use href="#wall" fill="url(#edge)" stroke="#97afce" strokeWidth=".8" />
        <use href="#case" transform="translate(0 3)" fill="#b0c2d9" />
        <use href="#case" fill="url(#silver)" stroke="#fff" strokeWidth="1.4" />
        <use href="#case" transform="translate(3 1.55) scale(.97)" stroke="#d1dfef" strokeWidth=".9" />
        <g transform="matrix(1.11 -.5 1 .55 86 52)">
          <use href="#etch" stroke="#92aaca" />
        </g>
        <g transform="matrix(1 .54 0 1 14 63)">
          <rect width="20" height="4" rx="2" fill="#6a97e2" />
          <rect x="1" width="17" height="2.4" rx="1" fill="#3074f8" />
          <rect x="45" y="-1.5" width="13" height="5.6" rx="2.5" fill="#7d94ae" />
        </g>
        <g transform="matrix(1 -.45 0 1 120 94)" fill="#637fa5" opacity=".9">
          {Array.from({ length: 12 }, (_, i) => (
            <rect key={i} x={i * 4.5} y="-3" width="2" height="7" rx="1" />
          ))}
        </g>
      </g>
      <g transform="translate(374 179) rotate(152)">
        <rect x="-7" y="-5" width="17" height="10" rx="3" fill="#68bdbf" />
        <rect x="3" y="-6" width="23" height="12" rx="3" fill="url(#plug)" />
        <rect x="25" y="-4" width="9.5" height="8" fill="#849eb9" />
        <path d="M28 -2h5m-5 4h5" stroke="#4a627e" />
      </g>
    </svg>
  )
}
