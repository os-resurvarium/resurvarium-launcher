// The page's one mutable state: main.js and the controls write it, the views only read it.
export const page = {
  lang: 'en',
  state: null,         // the last {type: 'state'} message
  server: undefined,   // the server's data; undefined: not asked yet, null: the server did not answer
  account: null,       // {email: '' when signed out, profile: the card or null, error, busy}
  progress: null,      // {stage, done, total, at, rate}: the last report on the check or a long job
  players: undefined,  // the Players tab: undefined until asked, null when the server did not answer
  newsIndex: 0,
};
