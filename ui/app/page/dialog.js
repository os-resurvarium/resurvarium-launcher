// The page's one question dialog (Close the old game?): Cancel is focused, so Enter never confirms by accident.
import {byId, setText} from './dom.js';
import {t} from './i18n.js';

export function closeDialog() {
  byId('modal').classList.add('hidden');
}

export function ask(title, text, yes, onYes) {
  setText('modal_title', title);
  setText('modal_text', text);
  setText('modal_yes', yes);
  setText('modal_no', t('cancel'));
  byId('modal').classList.remove('hidden');
  byId('modal_no').focus();
  byId('modal_no').onclick = closeDialog;
  byId('modal_yes').onclick = () => {
    closeDialog();
    onYes();
  };
}
