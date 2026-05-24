import PyPDF2
from pathlib import Path
reader = PyPDF2.PdfReader("OS_PA3.pdf")
text = "\n".join((page.extract_text() or "") for page in reader.pages)
Path("OS_PA3.txt").write_text(text, encoding="utf-8")
print("pages", len(reader.pages), "chars", len(text))
