/* info.h — C.5: the "Informacije" screens.
 *
 * src: FUN_0040fe00 (100 B wrapper) around the two text pages:
 *   FUN_0040f4c0  rules page    ("PRAVILA IGRE:")
 *   FUN_0040f780  objects page  ("OBJEKTI U IGRI:")
 * The caller (menu wheel item 3) runs the Screen binder pair around it.
 */
#ifndef AIRX_INFO_H
#define AIRX_INFO_H

void InfoScreen(void);   /* src: FUN_0040fe00 */

#endif
