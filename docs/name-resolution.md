# جدول نمادها و حل نام در فاز دوم

این بخش جدول نمادها، حوزه‌های واژگانی، اتصال شناسه‌ها و تحلیل محافظه‌کارانهٔ مقداردهی را روی AST موجود انجام می‌دهد. بررسی نوع، JSON، Completion، Hover و اتصال معنایی به CLI در این بخش پیاده‌سازی نشده‌اند.

## معماری و عمر داده‌ها

`semantics::Resolver` یک نتیجهٔ مستقل برای یک AST می‌سازد. گذر اول اعلان‌های سراسری را جمع می‌کند؛ گذر دوم initializerها و بدنه‌ها را تحلیل می‌کند. هیچ تغییری در AST انجام نمی‌شود. ارتباط‌ها در جدول‌های جانبی نگهداری می‌شوند.

`SymbolId` و `ScopeId` اندیس پایدار در نتیجهٔ تحلیل هستند. نمادها و حوزه‌ها در `deque` قرار دارند و افزودن عضو، آدرس اعضای قبلی را عوض نمی‌کند. شناسه‌ها میان دو نسخهٔ متفاوت فایل شناسهٔ دائمی نیستند. برای تحلیل دوباره یک Resolver جدید بسازید.

نتیجه مالک نمادها، حوزه‌ها، ارجاع‌ها و پیام‌هاست؛ اشاره‌گرهای `Node*` و `TypeRef::syntax` قرض‌گرفته‌شده‌اند. AST باید تا پایان استفاده از نتیجه زنده و بدون تغییر ساختاری بماند. RangeProvider فقط هنگام ساخت نتیجه خوانده می‌شود؛ دادهٔ بازه‌ها باید در طول ساخت معتبر باشد. APIهای خواندن نتیجه، داده‌ها را تغییر نمی‌دهند.

## قرارداد حوزه و اعلان

- حوزهٔ صفر سراسری است. پارامترها و بلوک اصلی تابع یک حوزه دارند. بنابراین `f: function void(x: integer) = { x: integer; }` اعلان تکراری است. هر بلوک داخلی حوزهٔ فرزند می‌سازد.
- گرامر پروژه اجازه می‌دهد تمام بدنهٔ یک شاخه یا حلقه یک اعلان بدون آکولاد باشد. صورت پروژه برای این حالت قاعدهٔ جداگانه‌ای مشخص نکرده است. اینجا اعلان را مانند یک بلوک تک‌دستوری در نظر می‌گیریم تا نام وارد شاخهٔ دیگر یا خط بعد نشود.
- جست‌وجو از داخلی‌ترین حوزه به بیرون است. نماد محلی قبل از انتهای نام اعلانش قابل مشاهده نیست؛ اگر هنوز به اعلان داخلی نرسیده باشیم، نام بیرونی قابل انتخاب است.
- نام متغیر در initializer خودش قابل مشاهده است؛ `x: integer = x;` به خود x وصل می‌شود و برای متغیر محلیِ مقداردهی‌نشده هشدار دارد.
- جمع‌آوری اولیهٔ globals باعث دسترسی به اعلان‌های آینده نمی‌شود. سیاست این نسخه، اعلان پیش از استفاده است؛ تابع از داخل بدنهٔ خودش قابل فراخوانی است، اما برای فراخوانی تابعی که پایین‌تر تعریف می‌شود، پروتوتایپ قبلی لازم است.
- صورت فاز دوم تأکید می‌کند ارجاع پیشرو نباید صرفاً به‌دلیل جمع‌آوری نام‌ها مجاز شود، ولی تمام جزئیات ترتیب اعلان را به‌تنهایی تعیین نمی‌کند. قرارداد بالا تفسیر محدودِ سازگار با حوزه‌های Cمانند است؛ اگر قرارداد کلاس متفاوت باشد، نقطهٔ تغییر `lookup` و فیلتر `visibleSymbols` است.
- پروتوتایپ و تعریف یک تابع در یک حوزه به یک نماد وصل می‌شوند. تمام اعلان‌ها و امضاهای نحوی آن‌ها نگهداری می‌شوند. تعریف دوم با بدنه خطاست. پروتوتایپ‌های تکرارشده برای بررسی سازگاری به Type Checker تحویل داده می‌شوند؛ پذیرش موقت آن‌ها تأیید سازگاری نوع نیست.
- پارامترهای پروتوتایپ حوزهٔ جدا دارند و با پایان پرانتز فهرست پارامترها از دسترس خارج می‌شوند. هر امضای تودرتو پرانتز پایانی خودش را دارد. Parser فعلی پروتوتایپ محلی را هم می‌پذیرد؛ در این نسخه آن اعلان یک binding محلی است. یکسان‌سازی هویت خارجی آن با تابع سراسری انجام نمی‌شود؛ دامنهٔ پشتیبانی اجباری، پروتوتایپ‌های سراسری است.
- نام‌های همسان در حوزه‌های متفاوت هویت مستقل دارند؛ نام یکسان در همان حوزه، به‌جز حالت تابع بالا، خطاست.

## خواندن، نوشتن و جریان مقداردهی

هر Reference دارای `Read`، `Write` یا `ReadWrite` است. `x = 1` مرجع نوشتن ثبت می‌کند و `is_used` را فعال نمی‌کند. در انتساب، RHS پیش از LHS بررسی می‌شود؛ `x = x + 1` خواندن x را قبل از مقداردهی می‌بیند. `x++` خواندن و نوشتن دارد و مقدار نامشخص قبلی را به مقداردهی معتبر تبدیل نمی‌کند. خواندن اندیس آرایه جدا از نوشتن عنصر ثبت می‌شود.

وضعیت تحلیل در `Flow::initialized` نگهداری می‌شود، نه در `Symbol::is_initialized`:

- پارامترها در ورود به تابع مقدار دارند.
- متغیر محلی scalar بدون initializer در مجموعه نیست.
- انتساب با RHS حل‌نشده، متغیر را مقداردهی‌شده نمی‌کند. نوع‌درستی RHS هنوز مسئول Type Checker است.
- در if/else اشتراک مجموعه‌های مسیرهای ادامه‌پذیر گرفته می‌شود. بدون else، مسیر اجرا نشدن then هم در نظر گرفته می‌شود.
- مسیر دارای return وارد اشتراک مسیرهای ادامه‌پذیر نمی‌شود. خواندن‌های بعد از return هنوز برای اتصال نحوی و ارجاع‌ها ثبت می‌شوند، ولی هشدار مقداردهی برای مسیر غیرقابل‌دسترسی تولید نمی‌شود.
- مقداردهی اولیه و شرط اول حلقه بررسی می‌شوند. اثر بدنه و گام به‌روزرسانی برای بعد از حلقه قطعی نیست. حلقهٔ بدون شرط در این گرامر مسیر خروج عادی ندارد.
- سمت راست `&&` و `||` ممکن است اجرا نشود؛ اثر مقداردهی آن با حالت اجرا نشدن ادغام می‌شود.
- `condition` مسیرهای درست و نادرست را برای `true`، `false`، پرانتز، `!`، `&&` و `||` جدا می‌کند. در انتساب به یک شناسه، نتیجهٔ شرط از سمت راست می‌آید و نوشتن فقط یک بار ثبت می‌شود. مثلاً در `if (p && (x = true)) print x;` مقدار x داخل شاخه قطعی است. محاسبهٔ عمومی عبارت‌های ثابت، تحلیل تکراری حلقه‌ها و اثر فراخوانی‌ها انجام نمی‌شود.
- مقداردهی پیش‌فرض آرایه‌ها صفر در نظر گرفته می‌شود. وضعیت جداگانهٔ هر عنصر دنبال نمی‌شود و نوشتن یک عنصر تمام آرایه را مقداردهی‌شده نمی‌کند.
- برای scalarهای سراسری بدون initializer، مقداردهی پیش‌فرض در آغاز برنامه فرض شده است. صورت فاز دوم این جزئیات را صریح تعیین نمی‌کند؛ این یک فرض ثبت‌شده است، نه نتیجهٔ تحلیل بین‌تابعی. بررسی ثابت‌بودن initializer سراسری، اندازهٔ آرایه و اعتبار lvalue به Type Checker تعلق دارد.

`is_initialized` خلاصهٔ وضعیت شناخته‌شده در خروج تحلیل‌شدهٔ حوزه است (برای globals مقدار پیش‌فرض و برای پارامترها مقدار ورودی). اگر هر دو شاخه با return تمام شوند، خلاصهٔ آن دو با اشتراک محاسبه می‌شود. این فیلد پاسخ وضعیت یک متغیر در مکان‌نمای دلخواه نیست. `is_used` یعنی دست‌کم یک ارجاع خواندن در AST باقی‌مانده دیده شده است؛ تحلیل dead-code انجام نمی‌شود. پیام Unused تنها برای متغیرها، پس از تحلیل صادر می‌شود؛ نه برای تابع و پارامتر.

## API و اتصال به سایر بخش‌ها

| API یا فیلد | کاربرد |
|---|---|
| `symbolFor(node)` | نماد اعلان یا شناسهٔ حل‌شده؛ برای نام حل‌نشده nullptr |
| `scopeFor(node)` | حوزهٔ مرتبط با گرهٔ پیمایش‌شده؛ در نبود اطلاعات nullopt |
| `scopeAt(location)` | داخلی‌ترین حوزه در بازهٔ منبع |
| `visibleSymbols(location)` | نمادهای قابل مشاهده در موقعیت، مرتب بر اساس نام |
| `visibleSymbols(scopeId, location)` | همان جست‌وجو با حوزهٔ معلوم توسط فراخواننده |
| `symbol(id).definition_loc` | محل نخستین اعلان |
| `symbol(id).declarations` | همهٔ اعلان‌ها؛ از جمله پروتوتایپ و تعریف |
| `symbol(id).references` | محل، طول، گره و نوع دسترسی هر استفاده |
| `symbol(id).signatures` | امضای هر اعلان تابع و وضعیت داشتن بدنه |
| `diagnostics()` | پیام‌های semantic با Severity و طول ناحیه |
| `positionQueriesAvailable()` | آیا تمام حوزه‌های ساخته‌شده بازهٔ معتبر دارند؟ |
| `hasIncompleteScopes()` | آیا Error در AST باقی‌مانده مشاهده شده است؟ |
| `positionInSource(text, file, line, column)` | تبدیل مختصات یک‌مبنایی به offset واقعی؛ رد مختصات نامعتبر |

ستایش و مصرف‌کنندهٔ Completion باید از هویت نمادها و خروجی `visibleSymbols` استفاده کنند؛ فیلتر پیشوند، رتبه‌بندی و تشخیص نوع آرگومان در این ماژول وجود ندارد. در نسخهٔ دارای `ScopeId`، اگر بازه‌ها معتبر باشند و موقعیت خارج از حوزهٔ داده‌شده باشد، فهرست خالی برمی‌گردد. برای انتخاب خودکار داخلی‌ترین حوزه از `visibleSymbols(location)` استفاده کنید.

### اتصال Type

هر `TypeRef` گرهٔ نحوی و نوع مشترک را نگه می‌دارد. پس از حل نام، Type Checker با `setSymbolType` و `setFunctionSignatureTypes` نوع‌ها را ثبت و سازگاری امضاها را بررسی می‌کند. پارامترهای یک نوع تابعی تودرتو حوزهٔ جدا دارند. عبارت اندازهٔ آرایه در همان حوزه تحلیل می‌شود.

### اتصال Diagnostic

همان `Diagnostic` موجود با سه فیلد انتهایی و پیش‌فرض توسعه یافته است: `severity`، `length` اختیاری و `has_location`. initializerهای قبلی همچنان معتبرند و چاپ عادی فاز اول تغییر نکرده است. Resolver برای توکن‌های واقعی شدت، فایل، خط، ستون و طول دقیق نام را ثبت می‌کند. اگر اطلاعات مکانی گم شده باشد، `has_location=false` و `length=nullopt` است؛ مصرف‌کننده نباید خط/ستون پیش‌فرض شیء Location را به‌عنوان دادهٔ واقعی نمایش دهد. JSON و ارتقای span پیام‌های قدیمی Lexer/Parser مسئول ماژول مشترک است.

### اتصال SourceRange

بازهٔ پیش‌فرض از `Node::location` تا `Node::end` است. بازه‌ها نیمه‌باز و برحسب بایت هستند. برای تبدیل خط و ستون یک‌مبنایی به موقعیت از `positionInSource` استفاده کنید.

بازهٔ حوزهٔ تابع از شروع اعلان تا پایان بدنه است تا مکان پارامترها در header را هم پوشش دهد؛ بلوک اصلی حوزهٔ اضافه ایجاد نمی‌کند. `RangeProvider` برای Program، FuncDecl دارای بدنه، BlockStmt داخلی و Type مربوط به پروتوتایپ فراخوانی می‌شود.

اگر `RangeProvider` برای گره بازه بدهد، آن بازه اولویت دارد. در مسیر `Analysis`، تابع `rangesFromTokens` فاصله‌ها و توضیحات ابتدا و انتهای فایل را هم در حوزهٔ سراسری لحاظ می‌کند. مکان‌نمای انتهای فایل در داخلی‌ترین بلوک باز باقی می‌ماند. بعد از آکولاد بسته، نمادهای بلوک دیگر در دسترس نیستند. بدون توکن‌ها، از روی AST به‌تنهایی نمی‌توان همهٔ این مرزها را تشخیص داد.

اگر حتی یک حوزهٔ ساخته‌شده فاقد بازه باشد، پرس‌وجوی موقعیتی nullopt/فهرست خالی برمی‌گرداند؛ انتخاب حدسی حوزهٔ سراسری ممنوع است. فراخواننده می‌تواند تا آماده شدن بازه‌ها از حوزهٔ مرتبط با گره و overload صریح استفاده کند. اگر Parser کل تابع را حذف کرده باشد، حتی این روش هم اطلاعات داخل تابع را ندارد.

نمونهٔ اتصال بدون تغییر CLI:

```cpp
Lexer lexer(source, filename);
auto tokens = lexer.scan();
Parser parser(tokens);
auto tree = parser.parse();
auto ranges = semantics::rangesFromTokens(*tree, tokens);
semantics::Resolver result(*tree, [&](const Node& n)
    -> std::optional<semantics::SourceRange> {
    auto found = ranges.find(&n);
    if (found == ranges.end()) return std::nullopt;
    return found->second;
});
auto position = semantics::positionInSource(source, filename, line, column);
if (position && result.positionQueriesAvailable()) {
    auto visible = result.visibleSymbols(*position);
    // Consumer builds completion or hover output from stable symbol IDs.
}
```

## AST ناقص و خطا

در گرهٔ `Error` فقط نمادهایی که در آن نقطه در دسترس‌اند ممکن است خوانده یا مقداردهی شده باشند. برای این نمادها پیام‌های نامطمئن حذف می‌شوند. اعلان‌های بعدی همچنان بررسی می‌شوند. مثلاً در `bad: integer = ; x: integer; print x;` هشدار خواندن x باقی می‌ماند.

محدودیت قابل بازتولید Parser فعلی:

```bminor
main: function integer() = {
    x: integer = 1;
    pri
```

در این نمونه Parser متغیر x را حفظ می‌کند اما عبارت ناقص `pri` به گرهٔ خطا تبدیل می‌شود. در انتهای فایل x قابل مشاهده است. Resolver شناسه‌های حذف‌شده را بازسازی نمی‌کند.

اگر یک مسیر سالم بدون مقداردهی به خواندن برسد، خطای نحوی در مسیر دیگر هشدار را حذف نمی‌کند. اگر تنها مسیر مشکوک ناقص باشد، هشدار نمی‌دهیم. در حلقه، مسیر اجرا نشدن بدنه جداگانه معتبر است. در آزمون درخت ناقص، حذف گرهٔ نوع تابع مانع بررسی بدنهٔ باقی‌مانده نمی‌شود. این آزمون رفتار حل‌کننده را مستقل از بازیابی Parser می‌سنجد.

## ساخت و آزمون

از ریشهٔ مخزن:

```sh
cmake -S . -B build/resolution
cmake --build build/resolution
ctest --test-dir build/resolution --output-on-failure
./build/resolution/resolver_tests
```

`resolver_tests` یک برنامهٔ assertion-based با شکست و exit code غیرصفر است. تست‌ها حتی در Release فعال می‌مانند.

برای بررسی حافظه در محیط سازگار:

```sh
cmake -S . -B build/resolution-sanitize \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build/resolution-sanitize
ctest --test-dir build/resolution-sanitize --output-on-failure
```

## تطبیق الزامات

| الزام | محل پیاده‌سازی | آزمون در resolver_tests.cpp |
|---|---|---|
| Symbol و هویت پایدار | resolver.hpp، deque و bindings | scopesAndBindings، errorsAndStability |
| حوزهٔ global، تابع، بلوک، پارامتر | makeScope، function، statement | scopesAndBindings، boundaryCases |
| جمع‌آوری و حل در دو گذر | سازندهٔ Resolver | functionsAndOrder |
| پروتوتایپ، تعریف، recursion و ترتیب اعلان | declare، lookup | functionsAndOrder |
| undefined، duplicate، shadowing | expression، declare | scopesAndBindings، functionsAndOrder |
| ثبت تمام استفاده‌های باقی‌مانده در AST | Reference، expression، target | scopesAndBindings، initialization |
| خواندن در برابر نوشتن و x++ | Access، target | initialization، boundaryCases |
| اعلان، انتساب، self-initializer | variable، expression | initialization، boundaryCases |
| if/else و return | Flow، merge، statement | initialization، boundaryCases |
| حلقه و short-circuit | statement، expression | initialization، boundaryCases |
| آرایه، global و پارامتر | variable، function، سازنده | initialization، scopesAndBindings |
| Unused پس از تحلیل | انتهای سازنده | initialization، errorsAndStability |
| دریافت نماد و حوزهٔ گره | symbolFor، scopeFor | scopesAndBindings، visibilityAndMetadata |
| visible symbols، shadowing، ترتیب قطعی | scopeAt، visibleSymbols | visibilityAndMetadata، boundaryCases |
| شدت و طول پیام و مکان ناموجود | Diagnostic، message | visibilityAndMetadata، boundaryCases |
| AST خطادار و ادامهٔ تحلیل | expression، uncertain_reads_، Flow | errorsAndStability، resolutionRegressions |
| انتهای فایل، امضای تودرتو و مسیرهای شرطی | rangesFromTokens، parameters، condition | resolutionRegressions |
| محدودهٔ پارامتر، انتساب در شرط، مکان دقیق پیام‌ها | rangesFromTokens، condition، merge، message | signatureAndFlowBoundaries |
| اتصال به ویرایشگر در حضور نام همسان و ورودی ناقص | symbolFor، visibleSymbols | editorBindings |
| انتساب به عنصر آرایه در شرط و ثبت یک‌بارهٔ اندیس | condition، target | indexedConditions |
| پارامتر ناقص در درخت آزمایشی و حفظ جایگاه پارامترهای بعدی | parameters، signature | errorsAndStability |
| اعلان تک‌دستوری، خروج از حوزه و نام‌های همسان | controlledStatement، visibleSymbols | controlledDeclarations |
| ترکیب مسیر ناقص و سالم، حلقه و بدنهٔ بدون نوع | merge، statement، function | partialPaths، errorsAndStability |
| مقایسهٔ شرط با ثابت بولی و جداسازی اثر اندازهٔ آرایه از اجرای برنامه | condition، typeExpressions | comparisonAndSizeFlow |
| حفظ فاز اول | بدون تغییر Parser/Lexer/CLI | bminor_tests، valid_sample، invalid_sample |

تعداد خط یا کامیت معیار پوشش نیست. رفتار قابل مشاهدهٔ نمادها، پیام‌ها، ارجاع‌ها و پیشنهادهای قابل‌مشاهده مبنای assertionهاست.
