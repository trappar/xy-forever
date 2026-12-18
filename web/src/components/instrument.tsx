// An illustration of the OP-XY. Draw the repeated hardware once, then lay it out on a 62-unit pitch.
const pitch = 62;
const tracks = [
  '∿',
  '⎓',
  '▣',
  '▥',
  '1',
  '2',
  '3',
  '4',
  '1 ◈',
  '2 ▲',
  '3 ∞',
  '4 CV',
  '5 ⊹',
  '6 ◯',
  '7 FX',
  '8 FX',
  '⠤⠊',
];
const controls = ['−', '+', 'shift', '••••', '✳', '÷', '◢', '◩', '◪', 'rnd', '⌁', '◕', '✤', '→•', '⊗', '✺', '✹'];
const lights = [1, 2, 3, 5, 8, 9, 14];

function Key({ x, y, label, light = false }: { x: number; y: number; label: string; light?: boolean }) {
  return (
    <g transform={`translate(${x} ${y})`}>
      <use href="#key" />
      {light && <use href="#led" />}
      {label === '▶' ? (
        <path d="M-5-8 8 0-5 8Z" fill="#ddd" />
      ) : (
        <text
          y={label.length > 1 ? 5 : 8}
          fontSize={label.length > 1 ? 14 : 22}
          fill={label === '●' ? '#ff513b' : '#ddd'}
        >
          {label}
        </text>
      )}
    </g>
  );
}

export function Instrument() {
  return (
    <svg aria-hidden viewBox="-3 -4 1160 430" textAnchor="middle" className="block w-full">
      <defs>
        <linearGradient id="case" x2=".9" y2="1">
          <stop stopColor="#4e4e51" />
          <stop offset=".5" stopColor="#262629" />
          <stop offset="1" stopColor="#101012" />
        </linearGradient>
        <linearGradient id="edge" x2=".35" y2="1">
          <stop stopColor="#999" />
          <stop offset=".55" stopColor="#424244" />
          <stop offset="1" stopColor="#1e1e20" />
        </linearGradient>
        <linearGradient id="cap" x2=".26" y2="1">
          <stop stopColor="white" stopOpacity=".24" />
          <stop offset=".11" stopColor="white" stopOpacity=".06" />
          <stop offset=".85" stopColor="black" stopOpacity=".06" />
          <stop offset="1" stopColor="black" stopOpacity=".32" />
        </linearGradient>
        <linearGradient id="knob">
          <stop stopColor="#161619" />
          <stop offset=".24" stopColor="#56565a" />
          <stop offset=".55" stopColor="#222225" />
          <stop offset="1" stopColor="#080809" />
        </linearGradient>
        <radialGradient id="shadow">
          <stop offset=".62" />
          <stop offset="1" stopOpacity="0" />
        </radialGradient>
        <pattern id="holes" width="8" height="8" patternUnits="userSpaceOnUse">
          <circle cx="4" cy="4.7" r="2.2" fill="#666" />
          <circle cx="4" cy="4" r="2.3" />
        </pattern>
        <pattern id="pixels" width="5" height="5" patternUnits="userSpaceOnUse">
          <circle cx="2" cy="2" r=".9" fill="#555" />
        </pattern>
        <g id="key">
          <circle cy="4" cx="1" r="29" fill="url(#shadow)" />
          <circle cy="2" r="22" stroke="black" strokeWidth="2" />
          <circle cy="-1" r="21.5" />
          <circle cy="-1" r="21.5" fill="url(#cap)" stroke="url(#cap)" strokeWidth="2" />
          <circle cy="-13" r="3" fill="black" opacity=".65" />
        </g>
        <circle id="led" cy="-13" r="3.7" fill="#fff" style={{ filter: 'drop-shadow(0 0 4px white)' }} />
      </defs>
      <g id="op-xy">
        <rect y="12" width="1140" height="410" rx="22" fill="#111113" stroke="#303034" />
        <rect width="1140" height="408" rx="21" fill="url(#case)" stroke="url(#edge)" strokeWidth="2" />
        <rect x="1140" y="310" width="12" height="38" rx="3" fill="#ddd" />
        <g transform="translate(18 18)" fill="#242427">
          <rect width="1054" height="372" fill="#060607" rx="5" />
          {/* Faceplate, cut into the speaker, display, encoders and six rows of keys. */}
          <rect width="1054" height="372" fill="url(#case)" rx="4" />
          <path
            d="M124 0v124m0-62h124m-62 0v62M248 0v124M496 0v124M620 0v124M744 0v124M868 0v124M992 0v124m0-62h62M0 124h1054M0 186h1054M0 248h1054M0 310h1054"
            stroke="#09090b"
            strokeWidth="3"
          />
          <rect x="10" y="10" width="104" height="104" rx="31" fill="url(#holes)" />
          <Key x={155} y={31} label="•" />
          <Key x={155} y={93} label="◒" />
          <Key x={217} y={93} label="◭" />
          <Key x={1023} y={31} label="⁞ı|ı⁞" />
          <Key x={1023} y={93} label="com" />
          <rect x="248" width="248" height="124" rx="6" fill="#040405" />
          <rect x="261" y="9" width="222" height="106" fill="url(#pixels)" />
          <path
            stroke="#ffa500"
            strokeWidth="8"
            fill="none"
            d="M372 62C343 22 330 25 321 25a37 37 0 0 0 0 74C339 99 352 87 372 62S405 25 423 25a37 37 0 0 1 0 74C405 99 392 87 372 62Z"
          />
          {['#28282b', '#86888b', '#c2c2c5', '#fafafa'].map((color, i) => (
            <g key={color} transform={`translate(${558 + 124 * i} 62)`}>
              <circle r="36" stroke="#09090a" strokeWidth="2" fill="url(#cap)" />
              <circle cx="4" cy="5" r="35" fill="url(#shadow)" />
              <rect x="-21" y="-32" width="42" height="50" rx="21" fill="url(#knob)" />
              <circle cy="-11" r="20" fill={color} stroke="url(#edge)" strokeWidth="2" />
              <circle cy="-11" r="20" fill="url(#cap)" />
            </g>
          ))}
          {tracks.map((label, i) => {
            const x = pitch * i;
            const grey = 48 + Math.floor(i / 2) * 24;
            return (
              <g key={label}>
                <path d={`M${x} 125v123m0 62v62`} stroke="#080808" strokeWidth="3" />
                <Key x={x + 31} y={155} label={label} light={i === 14} />
                <g fill={i === 16 ? '#212124' : `rgb(${grey} ${grey} ${grey + 4})`}>
                  <rect x={x + 1} y="187" width="60" height="60" rx="3" />
                  <rect x={x + 1} y="187" width="60" height="60" rx="3" fill="url(#cap)" />
                  <Key x={x + 31} y={217} label={i === 16 ? 'BAR' : ''} light={lights.includes(i)} />
                </g>
                <Key x={x + 31} y={341} label={controls[i]!} light={i === 7 || i === 11} />
              </g>
            );
          })}
          <path
            d="M62 248v62m62 0v-62m62 0v62m93 0v-62m62 0v62m93 0v-62m93 0v62m62 0v-62m93 0v62m62 0v-62m62 0v62m93 0v-62m62 0v62"
            stroke="#080809"
            strokeWidth="3"
          />
          {['●', '▶', '■'].map((label, i) => (
            <Key key={label} x={31 + i * pitch} y={279} label={label} />
          ))}
          {[4, 5, 6, 8, 9, 11, 12, 13, 15, 16].map((position, i) => (
            <Key key={position} x={position * pitch} y={279} label={String((i + 1) % 10)} />
          ))}
        </g>
        <path d="M1094 157h32m-16-15v62" stroke="#bbb" strokeDasharray="2 2" />
        <text transform="translate(1118 342) rotate(-90)" fill="#bbb" fontSize="21" letterSpacing="1">
          OP–XY
        </text>
        <path d="M575 390v21" stroke="#eee" strokeWidth="4" />
      </g>
    </svg>
  );
}

// The same drawing cropped around PLAY in the power-on instructions.
export function PlayKeyDetail() {
  return (
    <svg aria-hidden viewBox="-75 204 370 185" className="transport">
      <g transform="rotate(-9 111 297)">
        <use href="#op-xy" />
        <circle cx="111" cy="297" r="26" fill="none" stroke="#ffa500" strokeWidth="1.5" />
      </g>
    </svg>
  );
}
