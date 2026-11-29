// The page's dialog: a question (Cancel is focused, so Enter never confirms by accident) or a statement with one button.
import {byId, setText} from './dom.js';
import {t} from './i18n.js';

let onCancel = null;  // what closing a question without its yes tells native (Cancel, Escape)

export function closeDialog() {
  byId('modal').classList.add('hidden');
  const cancel = onCancel;
  onCancel = null;
  if (cancel) {
    cancel();
  }
}

// Something the player has to read, with nothing to decide.
export function tell(title, text) {
  onCancel = null;
  setText('modal_title', title);
  setText('modal_text', text);
  setText('modal_no', t('ok'));
  byId('modal_yes').classList.add('hidden');
  byId('modal').classList.remove('hidden');
  byId('modal_no').focus();
  byId('modal_no').onclick = closeDialog;
}

export function ask(title, text, yes, onYes, onNo = null) {
  onCancel = onNo;
  setText('modal_title', title);
  setText('modal_text', text);
  setText('modal_yes', yes);
  setText('modal_no', t('cancel'));
  byId('modal_yes').classList.remove('hidden');
  byId('modal').classList.remove('hidden');
  byId('modal_no').focus();
  byId('modal_no').onclick = closeDialog;
  byId('modal_yes').onclick = () => {
    onCancel = null;
    closeDialog();
    onYes();
  };
}
